#include <string.h>
#include "crc32.h"
#include "test_framework.h"

static void test_crc32_check_value(void)
{
    /* The standard "check" value every CRC-32 implementation must produce. */
    TEST_ASSERT_EQ(crc32_update(0U, "123456789", 9U), 0xCBF43926UL);
}

static void test_crc32_empty_is_zero(void)
{
    TEST_ASSERT_EQ(crc32_update(0U, "", 0U), 0U);
}

static void test_crc32_incremental_equals_one_shot(void)
{
    const char *msg = "The quick brown fox jumps over the lazy dog";
    size_t n = strlen(msg);
    uint32_t one = crc32_update(0U, msg, n);
    uint32_t inc = crc32_update(crc32_update(0U, msg, 10U), msg + 10, n - 10U);
    TEST_ASSERT_EQ(one, 0x414FA339UL);
    TEST_ASSERT_EQ(inc, one);
}

static void test_crc32_detects_single_bit_flip(void)
{
    uint8_t buf[64];
    for (unsigned i = 0; i < sizeof buf; i++) buf[i] = (uint8_t)i;
    uint32_t ref = crc32_update(0U, buf, sizeof buf);
    for (unsigned bit = 0; bit < sizeof buf * 8U; bit++) {
        buf[bit / 8U] ^= (uint8_t)(1U << (bit % 8U));
        TEST_ASSERT(crc32_update(0U, buf, sizeof buf) != ref);
        buf[bit / 8U] ^= (uint8_t)(1U << (bit % 8U));
    }
}

void suite_crc32(void);
void suite_crc32(void)
{
    RUN_TEST(test_crc32_check_value);
    RUN_TEST(test_crc32_empty_is_zero);
    RUN_TEST(test_crc32_incremental_equals_one_shot);
    RUN_TEST(test_crc32_detects_single_bit_flip);
}
