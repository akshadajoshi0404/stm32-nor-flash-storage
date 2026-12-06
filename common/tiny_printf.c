#include "tiny_printf.h"
#include <stdbool.h>
#include <stdint.h>

typedef struct {
    char  *buf;
    size_t size;
    size_t pos;    /* counts every char, even those that did not fit */
} out_t;

static void out_char(out_t *o, char c)
{
    if (o->pos + 1U < o->size) {
        o->buf[o->pos] = c;
    }
    o->pos++;
}

static void out_repeat(out_t *o, char c, int n)
{
    while (n-- > 0) {
        out_char(o, c);
    }
}

/* Converts to digits in tmp (reversed then fixed up). Returns length. */
static int format_unsigned(unsigned long long v, unsigned base, bool upper, char *tmp)
{
    const char *digits = upper ? "0123456789ABCDEF" : "0123456789abcdef";
    int n = 0;

    if (v <= 0xFFFFFFFFULL) {          /* 32-bit fast path: no 64-bit division */
        uint32_t v32 = (uint32_t)v;
        do {
            tmp[n++] = digits[v32 % base];
            v32 /= base;
        } while (v32 != 0U);
    } else {
        do {
            tmp[n++] = digits[v % base];
            v /= base;
        } while (v != 0U);
    }
    for (int i = 0; i < n / 2; i++) {  /* reverse in place */
        char t = tmp[i];
        tmp[i] = tmp[n - 1 - i];
        tmp[n - 1 - i] = t;
    }
    return n;
}

int tp_vsnprintf(char *buf, size_t size, const char *fmt, va_list ap)
{
    out_t o = { buf, size, 0U };

    while (*fmt != '\0') {
        char c = *fmt++;
        if (c != '%') {
            out_char(&o, c);
            continue;
        }

        bool left = false;
        bool zero = false;
        int  width = 0;
        int  prec = -1;
        int  lmod = 0;    /* 0 int, 1 long, 2 long long, 3 size_t */

        for (;;) {        /* flags */
            if (*fmt == '-')      { left = true; fmt++; }
            else if (*fmt == '0') { zero = true; fmt++; }
            else                  { break; }
        }
        if (*fmt == '*') {
            width = va_arg(ap, int);
            if (width < 0) { left = true; width = -width; }
            fmt++;
        } else {
            while (*fmt >= '0' && *fmt <= '9') {
                width = width * 10 + (*fmt++ - '0');
            }
        }
        if (*fmt == '.') {
            fmt++;
            prec = 0;
            if (*fmt == '*') {
                prec = va_arg(ap, int);
                fmt++;
            } else {
                while (*fmt >= '0' && *fmt <= '9') {
                    prec = prec * 10 + (*fmt++ - '0');
                }
            }
        }
        if (*fmt == 'l') {
            fmt++;
            lmod = 1;
            if (*fmt == 'l') { fmt++; lmod = 2; }
        } else if (*fmt == 'z') {
            fmt++;
            lmod = 3;
        }

        char spec = *fmt;
        if (spec == '\0') {
            break;
        }
        fmt++;

        char        tmp[24];
        const char *body = tmp;
        int         len = 0;
        const char *prefix = "";

        switch (spec) {
        case 'c':
            tmp[0] = (char)va_arg(ap, int);
            len = 1;
            break;
        case 's':
            body = va_arg(ap, const char *);
            if (body == NULL) {
                body = "(null)";
            }
            while (body[len] != '\0' && (prec < 0 || len < prec)) {
                len++;
            }
            zero = false;
            break;
        case 'd':
        case 'i': {
            long long v;
            if (lmod == 2)      v = va_arg(ap, long long);
            else if (lmod == 1) v = va_arg(ap, long);
            else if (lmod == 3) v = (long long)va_arg(ap, size_t);
            else                v = va_arg(ap, int);
            unsigned long long u = (v < 0) ? (0ULL - (unsigned long long)v) : (unsigned long long)v;
            if (v < 0) {
                prefix = "-";
            }
            len = format_unsigned(u, 10U, false, tmp);
            break;
        }
        case 'u':
        case 'x':
        case 'X': {
            unsigned long long u;
            if (lmod == 2)      u = va_arg(ap, unsigned long long);
            else if (lmod == 1) u = va_arg(ap, unsigned long);
            else if (lmod == 3) u = va_arg(ap, size_t);
            else                u = va_arg(ap, unsigned int);
            len = format_unsigned(u, (spec == 'u') ? 10U : 16U, spec == 'X', tmp);
            break;
        }
        case 'p': {
            uintptr_t p = (uintptr_t)va_arg(ap, void *);
            prefix = "0x";
            len = format_unsigned((unsigned long long)p, 16U, false, tmp);
            break;
        }
        case '%':
            tmp[0] = '%';
            len = 1;
            break;
        default:              /* unknown conversion: print it literally */
            out_char(&o, '%');
            out_char(&o, spec);
            continue;
        }

        int plen = 0;
        while (prefix[plen] != '\0') {
            plen++;
        }
        int pad = width - len - plen;

        if (!left && !zero) out_repeat(&o, ' ', pad);
        for (int i = 0; i < plen; i++) out_char(&o, prefix[i]);
        if (!left && zero)  out_repeat(&o, '0', pad);
        for (int i = 0; i < len; i++) out_char(&o, body[i]);
        if (left)           out_repeat(&o, ' ', pad);
    }

    if (size > 0U) {
        o.buf[(o.pos < size) ? o.pos : size - 1U] = '\0';
    }
    return (int)o.pos;
}

int tp_snprintf(char *buf, size_t size, const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    int n = tp_vsnprintf(buf, size, fmt, ap);
    va_end(ap);
    return n;
}
