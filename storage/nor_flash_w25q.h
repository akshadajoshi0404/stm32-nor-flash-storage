/**
 * @file    nor_flash_w25q.h
 * @brief   Adapter: exposes a region of a W25Q chip as a nor_flash_t partition.
 */
#ifndef NOR_FLASH_W25Q_H
#define NOR_FLASH_W25Q_H

#include "nor_flash.h"
#include "w25q.h"

/* offset and size must be multiples of 4 KiB and lie inside the chip. */
status_t nor_flash_w25q_init(nor_flash_t *part, w25q_t *dev, uint32_t offset, uint32_t size);

#endif /* NOR_FLASH_W25Q_H */
