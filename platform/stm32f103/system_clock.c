/**
 * @file    system_clock.c
 * @brief   Clock tree setup: 8 MHz HSE -> PLL x9 -> 72 MHz.
 *
 *   HSE 8MHz --> PLL x9 --> SYSCLK 72MHz --> AHB /1 = 72 MHz (core, DMA)
 *                                         +-> APB1 /2 = 36 MHz (max 36!)
 *                                         +-> APB2 /1 = 72 MHz (SPI1, USART1)
 *
 * ORDER MATTERS:
 *   Flash wait states must be raised BEFORE switching to the faster clock.
 *   Embedded flash needs 2 wait states above 48 MHz; running at 72 MHz with
 *   0 wait states makes the CPU fetch corrupted instructions (random faults).
 */
#include "platform.h"
#include "stm32f103.h"

#define HSE_STARTUP_SPINS   200000UL   /* ~25+ ms at 8 MHz HSI: generous */
#define PLL_LOCK_SPINS      200000UL

uint32_t SystemCoreClock = 8000000UL;  /* reset default: HSI 8 MHz */
static uint32_t s_pclk1 = 8000000UL;
static uint32_t s_pclk2 = 8000000UL;
static bool     s_hse_ok;

static bool wait_bits(volatile uint32_t *reg, uint32_t mask, uint32_t value, uint32_t spins)
{
    while (spins--) {
        if ((*reg & mask) == value) {
            return true;
        }
    }
    return false;
}

bool system_clock_init(void)
{
    uint32_t pll_src;
    uint32_t pll_mul;

    /* 1. Try to start the external 8 MHz crystal. */
    RCC->CR |= RCC_CR_HSEON;
    s_hse_ok = wait_bits(&RCC->CR, RCC_CR_HSERDY, RCC_CR_HSERDY, HSE_STARTUP_SPINS);

    if (s_hse_ok) {
        pll_src = RCC_CFGR_PLLSRC_HSE;   /* 8 MHz  x 9 = 72 MHz */
        pll_mul = 9U;
    } else {
        RCC->CR &= ~RCC_CR_HSEON;        /* crystal dead: use internal RC */
        pll_src = 0U;                    /* HSI/2 = 4 MHz x 16 = 64 MHz */
        pll_mul = 16U;
    }

    /* 2. Flash: 2 wait states + prefetch BEFORE raising the clock. */
    FLASH->ACR = FLASH_ACR_PRFTBE | FLASH_ACR_LATENCY_2WS;

    /* 3. Bus prescalers and PLL configuration (PLL must be off to change). */
    RCC->CFGR = RCC_CFGR_HPRE_DIV1 | RCC_CFGR_PPRE1_DIV2 | RCC_CFGR_PPRE2_DIV1 |
                pll_src | ((pll_mul - 2U) << RCC_CFGR_PLLMUL_Pos);

    /* 4. Start the PLL and wait for lock. */
    RCC->CR |= RCC_CR_PLLON;
    if (!wait_bits(&RCC->CR, RCC_CR_PLLRDY, RCC_CR_PLLRDY, PLL_LOCK_SPINS)) {
        return false;   /* stay on HSI 8 MHz; peripherals still work, just slower */
    }

    /* 5. Switch SYSCLK to the PLL and confirm the switch happened. */
    RCC->CFGR = (RCC->CFGR & ~RCC_CFGR_SW_Msk) | RCC_CFGR_SW_PLL;
    (void)wait_bits(&RCC->CFGR, RCC_CFGR_SWS_Msk, RCC_CFGR_SWS_PLL, PLL_LOCK_SPINS);

    SystemCoreClock = s_hse_ok ? 72000000UL : 64000000UL;
    s_pclk1 = SystemCoreClock / 2U;
    s_pclk2 = SystemCoreClock;
    return s_hse_ok;
}

bool     clock_hse_ok(void)   { return s_hse_ok; }
uint32_t clock_pclk1_hz(void) { return s_pclk1; }
uint32_t clock_pclk2_hz(void) { return s_pclk2; }
