/**
 * @file    uart.h
 * @brief   USART1 console: interrupt-driven RX into a ring buffer, polled TX.
 *
 * Why this split? (docs/04_DESIGN_DECISIONS.md, D21)
 *   RX: bytes arrive whenever the user types; polling could miss them while the
 *       CPU is busy erasing flash. An ISR + FIFO never loses input.
 *   TX: polled TX is simple, needs no buffer, and still works inside the
 *       HardFault handler where interrupts can no longer be trusted.
 */
#ifndef UART_H
#define UART_H

#include <stddef.h>
#include <stdint.h>

void     uart_init(uint32_t baud);
void     uart_putc(char c);                     /* blocking, polled */
void     uart_write(const char *s, size_t n);   /* converts "\n" to "\r\n" */
void     uart_puts(const char *s);
int      uart_getc(void);                       /* -1 when no byte waiting */
uint32_t uart_rx_dropped(void);                 /* bytes lost: FIFO full or HW overrun */

#endif /* UART_H */
