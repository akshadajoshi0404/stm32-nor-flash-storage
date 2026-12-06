#include "ring_buffer.h"
#include <stddef.h>

/* Prevents the compiler from reordering memory accesses across this point. */
#define RB_COMPILER_BARRIER() __asm volatile ("" ::: "memory")

bool rb_init(ring_buffer_t *rb, uint8_t *storage, uint32_t size_pow2)
{
    if (rb == NULL || storage == NULL || size_pow2 < 2U || (size_pow2 & (size_pow2 - 1U)) != 0U) {
        return false;
    }
    rb->buf  = storage;
    rb->mask = size_pow2 - 1U;
    rb->head = 0U;
    rb->tail = 0U;
    return true;
}

bool rb_put(ring_buffer_t *rb, uint8_t byte)
{
    uint32_t head = rb->head;
    if ((uint32_t)(head - rb->tail) > rb->mask) {
        return false;                      /* full: count == size */
    }
    rb->buf[head & rb->mask] = byte;
    RB_COMPILER_BARRIER();                 /* data visible before index moves */
    rb->head = head + 1U;
    return true;
}

bool rb_get(ring_buffer_t *rb, uint8_t *byte)
{
    uint32_t tail = rb->tail;
    if (tail == rb->head) {
        return false;                      /* empty */
    }
    *byte = rb->buf[tail & rb->mask];
    RB_COMPILER_BARRIER();                 /* read data before freeing the slot */
    rb->tail = tail + 1U;
    return true;
}

uint32_t rb_count(const ring_buffer_t *rb)
{
    return (uint32_t)(rb->head - rb->tail);
}

uint32_t rb_capacity(const ring_buffer_t *rb)
{
    return rb->mask + 1U;
}
