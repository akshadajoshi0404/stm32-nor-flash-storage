/**
 * @file    crc32.h
 * @brief   CRC-32 (IEEE 802.3 / zlib / Ethernet): poly 0x04C11DB7 reflected.
 *
 * Incremental: crc32_update(crc32_update(0, a, n), b, m) == crc32 of a||b.
 * Check value: crc32_update(0, "123456789", 9) == 0xCBF43926.
 */
#ifndef CRC32_H
#define CRC32_H

#include <stddef.h>
#include <stdint.h>

uint32_t crc32_update(uint32_t crc, const void *data, size_t len);

#endif /* CRC32_H */
