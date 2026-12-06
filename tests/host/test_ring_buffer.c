#include "ring_buffer.h"
#include "test_framework.h"

static void test_rb_rejects_non_power_of_two(void)
{
    ring_buffer_t rb;
    uint8_t s[12];
    TEST_ASSERT(!rb_init(&rb, s, 12U));
    TEST_ASSERT(!rb_init(&rb, s, 0U));
    TEST_ASSERT(rb_init(&rb, s, 8U));
}

static void test_rb_fifo_order_and_full_empty(void)
{
    ring_buffer_t rb;
    uint8_t s[8];
    uint8_t b;
    TEST_ASSERT(rb_init(&rb, s, 8U));
    TEST_ASSERT(!rb_get(&rb, &b));                  /* empty */
    for (uint8_t i = 0; i < 8U; i++) {
        TEST_ASSERT(rb_put(&rb, i));
    }
    TEST_ASSERT(!rb_put(&rb, 99U));                 /* full: all 8 slots usable */
    TEST_ASSERT_EQ(rb_count(&rb), 8);
    for (uint8_t i = 0; i < 8U; i++) {
        TEST_ASSERT(rb_get(&rb, &b));
        TEST_ASSERT_EQ(b, i);
    }
    TEST_ASSERT(!rb_get(&rb, &b));
}

static void test_rb_index_wraparound(void)
{
    /* Start the free-running indices just below UINT32_MAX to prove that
     * (head - tail) still gives the right count after they overflow. */
    ring_buffer_t rb;
    uint8_t s[4];
    uint8_t b;
    TEST_ASSERT(rb_init(&rb, s, 4U));
    rb.head = rb.tail = 0xFFFFFFFEUL;
    for (uint32_t round = 0; round < 10U; round++) {
        TEST_ASSERT(rb_put(&rb, (uint8_t)round));
        TEST_ASSERT(rb_put(&rb, (uint8_t)(round + 100U)));
        TEST_ASSERT_EQ(rb_count(&rb), 2);
        TEST_ASSERT(rb_get(&rb, &b));
        TEST_ASSERT_EQ(b, round);
        TEST_ASSERT(rb_get(&rb, &b));
        TEST_ASSERT_EQ(b, round + 100U);
    }
}

void suite_ring_buffer(void);
void suite_ring_buffer(void)
{
    RUN_TEST(test_rb_rejects_non_power_of_two);
    RUN_TEST(test_rb_fifo_order_and_full_empty);
    RUN_TEST(test_rb_index_wraparound);
}
