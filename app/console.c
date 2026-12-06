#include "console.h"
#include <stdarg.h>
#include "tiny_printf.h"
#include "uart.h"

void con_printf(const char *fmt, ...)
{
    char buf[160];
    va_list ap;
    va_start(ap, fmt);
    int n = tp_vsnprintf(buf, sizeof buf, fmt, ap);
    va_end(ap);
    if (n < 0) {
        return;
    }
    size_t len = ((size_t)n < sizeof buf) ? (size_t)n : sizeof buf - 1U;
    uart_write(buf, len);
}

void con_hexdump(uint32_t base_addr, const uint8_t *data, size_t len)
{
    for (size_t off = 0; off < len; off += 16U) {
        char line[80];
        int  p = tp_snprintf(line, sizeof line, "%06lX: ", (unsigned long)(base_addr + off));
        for (size_t i = 0; i < 16U; i++) {
            if (off + i < len) {
                p += tp_snprintf(line + p, sizeof line - (size_t)p, "%02X ", data[off + i]);
            } else {
                p += tp_snprintf(line + p, sizeof line - (size_t)p, "   ");
            }
        }
        p += tp_snprintf(line + p, sizeof line - (size_t)p, " |");
        for (size_t i = 0; i < 16U && off + i < len; i++) {
            uint8_t c = data[off + i];
            line[p++] = (c >= 0x20U && c < 0x7FU) ? (char)c : '.';
        }
        line[p++] = '|';
        line[p] = '\0';
        con_printf("%s\n", line);
    }
}
