/**
 * @file    w25q_port.c
 * @brief   "Port" (adapter) layer: the only place where the flash driver
 *          meets real hardware. Host tests provide a different port that
 *          talks to a software model of the chip instead.
 */
#include "w25q_port.h"
#include "dwt.h"
#include "spi.h"
#include "systick.h"

static void port_select(void *ctx)
{
    (void)ctx;
    spi_cs_assert();
}

static void port_deselect(void *ctx)
{
    (void)ctx;
    spi_cs_release();
}

static status_t port_transfer(void *ctx, const uint8_t *tx, uint8_t *rx, size_t len)
{
    (void)ctx;
    return spi_transfer(tx, rx, len);
}

static uint32_t port_millis(void *ctx)
{
    (void)ctx;
    return systick_ms();
}

static void port_delay_us(void *ctx, uint32_t us)
{
    (void)ctx;
    dwt_delay_us(us);
}

const w25q_port_t g_w25q_port_stm32 = {
    .ctx         = 0,
    .cs_select   = port_select,
    .cs_deselect = port_deselect,
    .transfer    = port_transfer,
    .millis      = port_millis,
    .delay_us    = port_delay_us,
};
