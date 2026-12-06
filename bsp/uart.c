#include "uart.h"
#include "board.h"
#include "gpio.h"
#include "platform.h"
#include "ring_buffer.h"
#include "stm32f103.h"

#define UART_RX_FIFO_SIZE 256U   /* power of two */

static uint8_t           s_rx_storage[UART_RX_FIFO_SIZE];
static ring_buffer_t     s_rx;
static volatile uint32_t s_rx_dropped;

void USART1_IRQHandler(void);
void USART1_IRQHandler(void)
{
    /* Reading SR then DR clears RXNE and also the overrun (ORE) flag. If ORE
     * were left set the interrupt would fire forever ("interrupt storm"). */
    uint32_t sr = USART1->SR;
    if (sr & (USART_SR_RXNE | USART_SR_ORE)) {
        uint8_t byte = (uint8_t)USART1->DR;
        if (sr & USART_SR_ORE) {
            s_rx_dropped++;                 /* a byte was lost in hardware */
        }
        if (!rb_put(&s_rx, byte)) {
            s_rx_dropped++;                 /* FIFO full: consumer too slow */
        }
    }
}

void uart_init(uint32_t baud)
{
    (void)rb_init(&s_rx, s_rx_storage, UART_RX_FIFO_SIZE);

    RCC->APB2ENR |= RCC_APB2ENR_IOPAEN | RCC_APB2ENR_USART1EN;

    gpio_config(GPIOA, CONSOLE_TX_PIN, GPIO_MODE_AF_PP_50MHZ);
    /* RX with pull-up: an unconnected RX line otherwise floats and the UART
     * receives noise as garbage characters / framing errors. */
    gpio_config(GPIOA, CONSOLE_RX_PIN, GPIO_MODE_IN_PULL);
    gpio_set(GPIOA, CONSOLE_RX_PIN);

    /* BRR = fPCLK / baud (16x oversampling: mantissa.fraction in 12.4 format).
     * 72 MHz / 115200 = 625 = 0x271 -> USARTDIV 39.0625, error 0 %. Rounded. */
    USART1->BRR = (clock_pclk2_hz() + baud / 2U) / baud;
    USART1->CR1 = USART_CR1_UE | USART_CR1_TE | USART_CR1_RE | USART_CR1_RXNEIE;

    NVIC_SetPriority(USART1_IRQn, IRQ_PRIO_UART_RX);
    NVIC_EnableIRQ(USART1_IRQn);
}

void uart_putc(char c)
{
    while ((USART1->SR & USART_SR_TXE) == 0U) { }
    USART1->DR = (uint8_t)c;
}

void uart_write(const char *s, size_t n)
{
    for (size_t i = 0; i < n; i++) {
        if (s[i] == '\n') {
            uart_putc('\r');
        }
        uart_putc(s[i]);
    }
}

void uart_puts(const char *s)
{
    while (*s != '\0') {
        if (*s == '\n') {
            uart_putc('\r');
        }
        uart_putc(*s++);
    }
}

int uart_getc(void)
{
    uint8_t b;
    return rb_get(&s_rx, &b) ? (int)b : -1;
}

uint32_t uart_rx_dropped(void)
{
    return s_rx_dropped;
}
