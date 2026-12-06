/**
 * @file    dwt.h
 * @brief   DWT cycle counter: cycle-accurate timing and microsecond delays.
 *
 * CYCCNT counts CPU clock cycles (13.9 ns at 72 MHz) and wraps every
 * 2^32 / 72e6 = 59.6 s. Use it for short measurements; use SysTick for long ones.
 */
#ifndef DWT_H
#define DWT_H

#include <stdbool.h>
#include <stdint.h>

bool     dwt_init(void);            /* false if the core has no working CYCCNT */
uint32_t dwt_cycles(void);
uint32_t dwt_cycles_to_us(uint32_t cycles);
void     dwt_delay_us(uint32_t us);

#endif /* DWT_H */
