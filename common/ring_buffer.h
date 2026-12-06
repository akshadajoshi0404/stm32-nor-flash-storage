/**
 * @file    ring_buffer.h
 * @brief   Lock-free single-producer / single-consumer byte FIFO.
 *
 * Typical use: UART RX ISR is the producer, main loop is the consumer.
 * No interrupt masking is needed because:
 *   - only the producer writes `head`, only the consumer writes `tail`;
 *   - indices are 32-bit (single, atomic load/store on Cortex-M3);
 *   - the producer stores the DATA before publishing the new head
 *     (compiler barrier keeps that order).
 * Indices run freely and wrap naturally; size must be a power of two so that
 * "index & mask" replaces the slow modulo and (head - tail) is always the count.
 *
 * On a multi-core system (or a core with a weakly ordered memory system such
 * as Cortex-A) the barrier must become a real memory barrier (DMB) or C11 atomics.
 */
#ifndef RING_BUFFER_H
#define RING_BUFFER_H

#include <stdbool.h>
#include <stdint.h>

typedef struct {
    uint8_t          *buf;
    uint32_t          mask;   /* size - 1 */
    volatile uint32_t head;   /* written by producer only */
    volatile uint32_t tail;   /* written by consumer only */
} ring_buffer_t;

bool     rb_init(ring_buffer_t *rb, uint8_t *storage, uint32_t size_pow2);
bool     rb_put(ring_buffer_t *rb, uint8_t byte);     /* false if full  */
bool     rb_get(ring_buffer_t *rb, uint8_t *byte);    /* false if empty */
uint32_t rb_count(const ring_buffer_t *rb);
uint32_t rb_capacity(const ring_buffer_t *rb);

#endif /* RING_BUFFER_H */
