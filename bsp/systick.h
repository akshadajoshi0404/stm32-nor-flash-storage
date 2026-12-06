/**
 * @file    systick.h
 * @brief   1 ms system tick + wrap-safe timeouts.
 */
#ifndef SYSTICK_H
#define SYSTICK_H

#include <stdbool.h>
#include <stdint.h>

void     systick_init(uint32_t core_hz);
uint32_t systick_ms(void);               /* ms since boot, wraps after 49.7 days */
void     systick_delay_ms(uint32_t ms);  /* waits AT LEAST ms */

/* Wrap-safe: unsigned subtraction gives the right elapsed time even when the
 * counter overflowed between start and now. NEVER write (now > start + t). */
static inline bool systick_elapsed(uint32_t start, uint32_t timeout_ms)
{
    return (uint32_t)(systick_ms() - start) >= timeout_ms;
}

#endif /* SYSTICK_H */
