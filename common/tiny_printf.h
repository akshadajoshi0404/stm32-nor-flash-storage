/**
 * @file    tiny_printf.h
 * @brief   Small, reentrant, allocation-free snprintf.
 *
 * Supported: %c %s %d %i %u %x %X %p %%, flags '-' '0', width, '*',
 * precision for strings (%.*s), length modifiers l, ll, z.
 * No floating point (keeps code small; we never print floats).
 *
 * newlib's printf pulls in 20+ KiB and may call malloc; newlib-nano is smaller
 * but still several KiB. This is ~1 KiB and safe to call from any context.
 */
#ifndef TINY_PRINTF_H
#define TINY_PRINTF_H

#include <stdarg.h>
#include <stddef.h>

/* Lets GCC type-check format strings against arguments like it does for
 * printf. "gnu_printf" = GNU/C99 rules (%zu, %lld) on every host, including
 * MinGW where plain "printf" would mean the Microsoft runtime's rules. */
#if defined(__GNUC__) && !defined(__clang__)
#define TP_PRINTF_FORMAT(fmt_idx, args_idx) __attribute__((format(gnu_printf, fmt_idx, args_idx)))
#else
#define TP_PRINTF_FORMAT(fmt_idx, args_idx) __attribute__((format(printf, fmt_idx, args_idx)))
#endif

/* Returns the number of characters that WOULD have been written (C99 rule),
 * so (ret >= size) means the output was truncated. Always NUL-terminates. */
int tp_vsnprintf(char *buf, size_t size, const char *fmt, va_list ap);
int tp_snprintf(char *buf, size_t size, const char *fmt, ...) TP_PRINTF_FORMAT(3, 4);

#endif /* TINY_PRINTF_H */
