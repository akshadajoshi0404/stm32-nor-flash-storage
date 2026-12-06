/**
 * @file    crc32.c
 * @brief   Nibble-table (16 entries) CRC-32.
 *
 * Three classic implementations, trading flash for speed:
 *   bit-by-bit          : 0 B table,  ~8 loop iterations per byte (slowest)
 *   nibble table (this) : 64 B table, 2 lookups per byte
 *   byte table          : 1 KiB table, 1 lookup per byte (fastest)
 * On a 64 KiB MCU the 64-byte table is the sweet spot. The STM32F1 hardware CRC
 * unit is NOT used: it computes CRC-32/MPEG-2 (non-reflected, 32-bit words only),
 * which differs from the standard CRC-32 and would not run in host tests.
 */
#include "crc32.h"

static const uint32_t s_crc_nibble[16] = {
    0x00000000UL, 0x1DB71064UL, 0x3B6E20C8UL, 0x26D930ACUL,
    0x76DC4190UL, 0x6B6B51F4UL, 0x4DB26158UL, 0x5005713CUL,
    0xEDB88320UL, 0xF00F9344UL, 0xD6D6A3E8UL, 0xCB61B38CUL,
    0x9B64C2B0UL, 0x86D3D2D4UL, 0xA00AE278UL, 0xBDBDF21CUL
};

uint32_t crc32_update(uint32_t crc, const void *data, size_t len)
{
    const uint8_t *p = (const uint8_t *)data;
    crc = ~crc;
    while (len--) {
        crc ^= *p++;
        crc = (crc >> 4) ^ s_crc_nibble[crc & 0x0FU];
        crc = (crc >> 4) ^ s_crc_nibble[crc & 0x0FU];
    }
    return ~crc;
}
