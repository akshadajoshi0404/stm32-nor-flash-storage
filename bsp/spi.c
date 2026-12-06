/**
 * @file    spi.c
 * @brief   SPI1 master with polled and DMA transfer paths.
 *
 * DMA REQUEST MAPPING (RM0008 table 78): SPI1_RX -> DMA1 Ch2, SPI1_TX -> DMA1 Ch3.
 *
 * WHY BOTH DMA CHANNELS EVEN FOR "READ ONLY" OR "WRITE ONLY"?
 *   SPI is full duplex: every byte clocked out clocks a byte in.
 *   - Reading: something must WRITE DR to generate clocks -> TX channel sends a
 *     constant 0xFF from one byte of memory (memory increment OFF).
 *   - Writing: received bytes must be READ from DR, or the OVR flag is set and
 *     the next real read returns stale data -> RX channel drains into a dummy byte.
 *   RX completion (not TX) marks the end, because the last RX byte arrives only
 *   after the last TX byte has fully shifted out.
 *
 * CACHE NOTE: Cortex-M3 has no data cache, so DMA buffers need no cache
 * maintenance here. On Cortex-M7 / Cortex-A (e.g. Snapdragon) you must clean
 * the cache before TX DMA and invalidate it after RX DMA, with cache-line
 * aligned buffers - a classic interview question.
 */
#include "spi.h"
#include "board.h"
#include "gpio.h"
#include "platform.h"
#include "stm32f103.h"
#include "systick.h"

#define SPI_HW_MAX_HZ       18000000UL   /* DS5319: SPI master fSCK max */
#define SPI_SPIN_LIMIT      100000UL     /* bounded polling: never hang forever */
#define DMA_MAX_ITEMS       0xFFFFU      /* CNDTR is 16 bits */

enum { DMA_BUSY = 0, DMA_DONE = 1, DMA_FAIL = -1 };

static volatile int s_dma_state;
static bool         s_dma_enabled = true;
static uint32_t     s_hz;
static spi_stats_t  s_stats;
static const uint8_t s_dummy_tx = 0xFFU;
static uint8_t       s_dummy_rx;

/* ---------------------------------------------------------------------------
 * Interrupt handlers
 * ------------------------------------------------------------------------- */
void DMA1_Channel2_IRQHandler(void);
void DMA1_Channel2_IRQHandler(void)
{
    uint32_t isr = DMA1->ISR;
    /* Clear the flag FIRST. On Cortex-M the write to IFCR goes through a
     * write buffer + the APB bridge; clearing it as the very last instruction
     * can let the ISR return before the flag is really cleared, and the NVIC
     * re-enters the handler a second time ("phantom interrupt"). */
    DMA1->IFCR = DMA_IFCR_CGIF2;
    if (isr & DMA_ISR_TEIF2) {
        s_dma_state = DMA_FAIL;
    } else if (isr & DMA_ISR_TCIF2) {
        s_dma_state = DMA_DONE;
    }
}

void DMA1_Channel3_IRQHandler(void);
void DMA1_Channel3_IRQHandler(void)
{
    uint32_t isr = DMA1->ISR;
    DMA1->IFCR = DMA_IFCR_CGIF3;
    if (isr & DMA_ISR_TEIF3) {
        s_dma_state = DMA_FAIL;
    }
}

/* ---------------------------------------------------------------------------
 * Helpers
 * ------------------------------------------------------------------------- */
static status_t wait_sr_set(uint32_t mask)
{
    uint32_t spins = SPI_SPIN_LIMIT;
    while ((SPI1->SR & mask) == 0U) {
        if (--spins == 0U) {
            s_stats.timeouts++;
            return STATUS_ERR_BUS;
        }
    }
    return STATUS_OK;
}

static status_t wait_not_busy(void)
{
    uint32_t spins = SPI_SPIN_LIMIT;
    while (SPI1->SR & SPI_SR_BSY) {
        if (--spins == 0U) {
            s_stats.timeouts++;
            return STATUS_ERR_BUS;
        }
    }
    return STATUS_OK;
}

/* ---------------------------------------------------------------------------
 * Public API
 * ------------------------------------------------------------------------- */
status_t spi_init(uint32_t max_hz)
{
    RCC->APB2ENR |= RCC_APB2ENR_IOPAEN | RCC_APB2ENR_SPI1EN;
    RCC->AHBENR  |= RCC_AHBENR_DMA1EN;

    /* Drive /CS high BEFORE turning the pin into an output, otherwise the pin
     * starts at ODR=0 and the flash sees a short false "select" glitch. */
    gpio_set(FLASH_SPI_CS_PORT, FLASH_SPI_CS_PIN);
    gpio_config(FLASH_SPI_CS_PORT, FLASH_SPI_CS_PIN, GPIO_MODE_OUT_PP_50MHZ);

    gpio_config(GPIOA, FLASH_SPI_SCK_PIN,  GPIO_MODE_AF_PP_50MHZ);
    gpio_config(GPIOA, FLASH_SPI_MOSI_PIN, GPIO_MODE_AF_PP_50MHZ);
    /* MISO with pull-up: with no flash attached the line reads 0xFF instead of
     * random noise, so "no device" is detected reliably from the JEDEC ID. */
    gpio_config(GPIOA, FLASH_SPI_MISO_PIN, GPIO_MODE_IN_PULL);
    gpio_set(GPIOA, FLASH_SPI_MISO_PIN);

    /* Static DMA configuration: both channels point at SPI1->DR. */
    DMA1_Channel2->CCR  = 0U;
    DMA1_Channel3->CCR  = 0U;
    DMA1_Channel2->CPAR = (uint32_t)&SPI1->DR;
    DMA1_Channel3->CPAR = (uint32_t)&SPI1->DR;
    NVIC_SetPriority(DMA1_Channel2_IRQn, IRQ_PRIO_DMA_SPI);
    NVIC_SetPriority(DMA1_Channel3_IRQn, IRQ_PRIO_DMA_SPI);
    NVIC_EnableIRQ(DMA1_Channel2_IRQn);
    NVIC_EnableIRQ(DMA1_Channel3_IRQn);

    (void)spi_set_speed(max_hz);
    return STATUS_OK;
}

uint32_t spi_set_speed(uint32_t max_hz)
{
    uint32_t pclk = clock_pclk2_hz();
    uint32_t br = 0U;

    if (max_hz > SPI_HW_MAX_HZ) {
        max_hz = SPI_HW_MAX_HZ;
    }
    /* SCK = PCLK / 2^(BR+1): pick the fastest setting not above max_hz. */
    while (br < 7U && (pclk >> (br + 1U)) > max_hz) {
        br++;
    }
    s_hz = pclk >> (br + 1U);

    SPI1->CR1 = 0U;   /* SPE=0: BR must not change while enabled */
    SPI1->CR2 = 0U;
    /* MSTR: master. SSM+SSI: NSS managed in software and held "high"
     * internally. Without SSI=1 the SPI sees its own NSS low, raises a
     * mode fault (MODF) and silently drops out of master mode.
     * CPOL=0, CPHA=0 -> SPI mode 0 (W25Q supports modes 0 and 3). */
    SPI1->CR1 = SPI_CR1_MSTR | SPI_CR1_SSM | SPI_CR1_SSI | (br << SPI_CR1_BR_Pos);
    SPI1->CR1 |= SPI_CR1_SPE;
    return s_hz;
}

uint32_t spi_get_speed(void)          { return s_hz; }
void spi_set_dma_enabled(bool enable) { s_dma_enabled = enable; }
bool spi_dma_enabled(void)            { return s_dma_enabled; }
const spi_stats_t *spi_stats(void)    { return &s_stats; }

void spi_cs_assert(void)
{
    gpio_clear(FLASH_SPI_CS_PORT, FLASH_SPI_CS_PIN);
}

void spi_cs_release(void)
{
    gpio_set(FLASH_SPI_CS_PORT, FLASH_SPI_CS_PIN);
    /* W25Q128JV tSHSL2 = 50 ns minimum /CS-high time after a program or erase
     * command before the next command. 4 NOPs = 55 ns at 72 MHz, plus call
     * overhead: guaranteed even if two commands are issued back to back. */
    __NOP(); __NOP(); __NOP(); __NOP();
}

status_t spi_transfer_polled(const uint8_t *tx, uint8_t *rx, size_t len)
{
    s_stats.polled_transfers++;
    for (size_t i = 0; i < len; i++) {
        if (wait_sr_set(SPI_SR_TXE) != STATUS_OK) {
            return STATUS_ERR_BUS;
        }
        SPI1->DR = (tx != NULL) ? tx[i] : 0xFFU;
        /* Wait for the byte clocked IN by this transfer. Reading RXNE per byte
         * keeps TX and RX in lock-step, so the receiver can never overrun. */
        if (wait_sr_set(SPI_SR_RXNE) != STATUS_OK) {
            return STATUS_ERR_BUS;
        }
        uint8_t in = (uint8_t)SPI1->DR;
        if (rx != NULL) {
            rx[i] = in;
        }
    }
    /* BSY must be 0 before the caller releases /CS, else the last bit is cut. */
    return wait_not_busy();
}

static status_t dma_chunk(const uint8_t *tx, uint8_t *rx, uint16_t n)
{
    DMA1_Channel2->CCR = 0U;
    DMA1_Channel3->CCR = 0U;
    DMA1->IFCR = DMA_IFCR_CGIF2 | DMA_IFCR_CGIF3;

    /* Drain any stale byte / overrun left from earlier traffic. */
    (void)SPI1->DR;
    (void)SPI1->SR;

    s_dma_state = DMA_BUSY;

    /* RX: peripheral -> memory, higher priority than TX so it is serviced
     * first and can never be overrun by the next incoming byte. */
    DMA1_Channel2->CMAR  = (rx != NULL) ? (uint32_t)rx : (uint32_t)&s_dummy_rx;
    DMA1_Channel2->CNDTR = n;
    DMA1_Channel2->CCR   = ((rx != NULL) ? DMA_CCR_MINC : 0U) |
                           DMA_CCR_PL_HIGH | DMA_CCR_TCIE | DMA_CCR_TEIE;

    /* TX: memory -> peripheral. */
    DMA1_Channel3->CMAR  = (tx != NULL) ? (uint32_t)tx : (uint32_t)&s_dummy_tx;
    DMA1_Channel3->CNDTR = n;
    DMA1_Channel3->CCR   = ((tx != NULL) ? DMA_CCR_MINC : 0U) |
                           DMA_CCR_DIR | DMA_CCR_PL_MEDIUM | DMA_CCR_TEIE;

    /* Arm RX before TX so no received byte can be missed, then let the SPI
     * raise DMA requests. TX starts immediately because TXE is already 1. */
    DMA1_Channel2->CCR |= DMA_CCR_EN;
    DMA1_Channel3->CCR |= DMA_CCR_EN;
    SPI1->CR2 |= SPI_CR2_RXDMAEN | SPI_CR2_TXDMAEN;

    /* Timeout = transfer time at the current clock + 10 ms margin. */
    uint32_t timeout_ms = 10U + (uint32_t)(((uint64_t)n * 8U * 1000U) / s_hz);
    uint32_t start = systick_ms();
    status_t st = STATUS_OK;
    while (s_dma_state == DMA_BUSY) {
        if (systick_elapsed(start, timeout_ms)) {
            s_stats.timeouts++;
            st = STATUS_ERR_TIMEOUT;
            break;
        }
    }
    if (st == STATUS_OK && s_dma_state == DMA_FAIL) {
        s_stats.dma_errors++;
        st = STATUS_ERR_BUS;
    }

    /* Close-down sequence (RM0008 25.3.9): wait TXE, then BSY=0, then disable. */
    if (wait_sr_set(SPI_SR_TXE) != STATUS_OK || wait_not_busy() != STATUS_OK) {
        st = STATUS_ERR_BUS;
    }
    SPI1->CR2 &= ~(SPI_CR2_RXDMAEN | SPI_CR2_TXDMAEN);
    DMA1_Channel2->CCR = 0U;
    DMA1_Channel3->CCR = 0U;
    return st;
}

status_t spi_transfer_dma(const uint8_t *tx, uint8_t *rx, size_t len)
{
    s_stats.dma_transfers++;
    while (len > 0U) {
        uint16_t n = (len > DMA_MAX_ITEMS) ? (uint16_t)DMA_MAX_ITEMS : (uint16_t)len;
        status_t st = dma_chunk(tx, rx, n);
        if (st != STATUS_OK) {
            return st;
        }
        if (tx != NULL) tx += n;
        if (rx != NULL) rx += n;
        len -= n;
    }
    return STATUS_OK;
}

status_t spi_transfer(const uint8_t *tx, uint8_t *rx, size_t len)
{
    if (len == 0U) {
        return STATUS_OK;
    }
    if (s_dma_enabled && len >= SPI_DMA_THRESHOLD) {
        return spi_transfer_dma(tx, rx, len);
    }
    return spi_transfer_polled(tx, rx, len);
}
