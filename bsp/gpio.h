/**
 * @file    gpio.h
 * @brief   STM32F1 GPIO helpers.
 *
 * The F1 family (unlike F4/L4/G0...) configures each pin with 4 bits in
 * CRL (pins 0-7) or CRH (pins 8-15):   [CNF1 CNF0 MODE1 MODE0]
 *   MODE = 00 input, 01 output 10 MHz, 10 output 2 MHz, 11 output 50 MHz
 *   CNF (input)  = 00 analog, 01 floating, 10 pull-up/down (ODR picks which)
 *   CNF (output) = 00 push-pull, 01 open-drain, 10 AF push-pull, 11 AF open-drain
 */
#ifndef GPIO_H
#define GPIO_H

#include <stdint.h>
#include "stm32f103.h"

#define GPIO_MODE_IN_ANALOG      0x0U
#define GPIO_MODE_IN_FLOATING    0x4U
#define GPIO_MODE_IN_PULL        0x8U   /* then gpio_set() = pull-up, gpio_clear() = pull-down */
#define GPIO_MODE_OUT_PP_2MHZ    0x2U
#define GPIO_MODE_OUT_PP_50MHZ   0x3U
#define GPIO_MODE_AF_PP_50MHZ    0xBU

/* Read-modify-write of CRL/CRH: call during init only (not from ISRs). */
void gpio_config(GPIO_TypeDef *port, uint32_t pin, uint32_t mode);

/* BSRR/BRR writes are ATOMIC: they change only the selected pin, so an ISR
 * touching another pin of the same port can never be corrupted. Compare with
 * "ODR |= bit", a read-modify-write that can lose an ISR's update. */
static inline void gpio_set(GPIO_TypeDef *port, uint32_t pin)   { port->BSRR = 1UL << pin; }
static inline void gpio_clear(GPIO_TypeDef *port, uint32_t pin) { port->BRR  = 1UL << pin; }

static inline void gpio_toggle(GPIO_TypeDef *port, uint32_t pin)
{
    uint32_t bit = 1UL << pin;
    port->BSRR = (port->ODR & bit) ? (bit << 16) : bit;
}

static inline uint32_t gpio_read(const GPIO_TypeDef *port, uint32_t pin)
{
    return (port->IDR >> pin) & 1U;
}

#endif /* GPIO_H */
