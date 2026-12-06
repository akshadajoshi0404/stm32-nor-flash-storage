/**
 * @file    console.h
 * @brief   printf-style output over the UART console.
 */
#ifndef CONSOLE_H
#define CONSOLE_H

#include <stddef.h>
#include <stdint.h>
#include "tiny_printf.h"

/* The format attribute makes GCC type-check every call like real printf. */
void con_printf(const char *fmt, ...) TP_PRINTF_FORMAT(1, 2);
void con_hexdump(uint32_t base_addr, const uint8_t *data, size_t len);

#endif /* CONSOLE_H */
