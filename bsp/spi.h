/**
 * @file    spi.h
 * @brief   SPI1 master driver: mode 0, 8-bit, MSB first, software chip select.
 *
 * Two transfer engines behind one API:
 *   - polled : CPU writes/reads every byte. Lowest latency for tiny transfers
 *              (command + address bytes).
 *   - DMA    : DMA1 channel 2 (RX) + channel 3 (TX) move the data; the CPU
 *              only sets up and waits for the "transfer complete" interrupt.
 * spi_transfer() picks DMA for transfers >= SPI_DMA_THRESHOLD bytes, because
 * below that the DMA setup cost exceeds the time saved.
 */
#ifndef SPI_H
#define SPI_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "status.h"

#define SPI_DMA_THRESHOLD 16U

typedef struct {
    uint32_t polled_transfers;
    uint32_t dma_transfers;
    uint32_t dma_errors;
    uint32_t timeouts;
} spi_stats_t;

status_t spi_init(uint32_t max_hz);
uint32_t spi_set_speed(uint32_t max_hz);   /* returns the actual SCK frequency */
uint32_t spi_get_speed(void);
void     spi_set_dma_enabled(bool enable);
bool     spi_dma_enabled(void);
const spi_stats_t *spi_stats(void);

void spi_cs_assert(void);    /* drive /CS low  */
void spi_cs_release(void);   /* drive /CS high */

/* Full duplex. tx == NULL sends 0xFF bytes; rx == NULL discards received data. */
status_t spi_transfer(const uint8_t *tx, uint8_t *rx, size_t len);
status_t spi_transfer_polled(const uint8_t *tx, uint8_t *rx, size_t len);
status_t spi_transfer_dma(const uint8_t *tx, uint8_t *rx, size_t len);

#endif /* SPI_H */
