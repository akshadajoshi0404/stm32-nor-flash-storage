#include "nor_flash_w25q.h"
#include <stddef.h>

static status_t op_read(void *ctx, uint32_t addr, void *buf, size_t len)
{
    return w25q_read((w25q_t *)ctx, addr, buf, len);
}

static status_t op_program(void *ctx, uint32_t addr, const void *buf, size_t len)
{
    return w25q_program((w25q_t *)ctx, addr, buf, len);
}

static status_t op_erase(void *ctx, uint32_t addr)
{
    return w25q_erase((w25q_t *)ctx, W25Q_ERASE_4K, addr);
}

static const nor_flash_ops_t s_w25q_ops = {
    .read         = op_read,
    .program      = op_program,
    .erase_sector = op_erase,
};

status_t nor_flash_w25q_init(nor_flash_t *part, w25q_t *dev, uint32_t offset, uint32_t size)
{
    if (part == NULL || dev == NULL) {
        return STATUS_ERR_PARAM;
    }
    if (!dev->ready) {
        return STATUS_ERR_STATE;
    }
    if ((offset % W25Q_SECTOR_SIZE) != 0U || (size % W25Q_SECTOR_SIZE) != 0U || size == 0U ||
        offset > dev->capacity || size > dev->capacity - offset) {
        return STATUS_ERR_PARAM;
    }
    part->ops         = &s_w25q_ops;
    part->ctx         = dev;
    part->offset      = offset;
    part->size        = size;
    part->sector_size = W25Q_SECTOR_SIZE;
    return STATUS_OK;
}
