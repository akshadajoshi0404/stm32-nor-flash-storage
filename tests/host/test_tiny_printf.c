#include <stdio.h>
#include <string.h>
#include "test_framework.h"
#include "tiny_printf.h"

#define CHECK_FMT(expected, ...) do { \
        char fmt_out_[64]; \
        int fmt_n_ = tp_snprintf(fmt_out_, sizeof fmt_out_, __VA_ARGS__); \
        if (strcmp(fmt_out_, (expected)) != 0) { \
            char fmt_msg_[160]; \
            snprintf(fmt_msg_, sizeof fmt_msg_, "expected \"%s\", got \"%s\"", (expected), fmt_out_); \
            test_fail(__FILE__, __LINE__, fmt_msg_); \
            return; \
        } \
        TEST_ASSERT_EQ(fmt_n_, (int)strlen(expected)); \
    } while (0)

static void test_printf_integers(void)
{
    CHECK_FMT("0", "%d", 0);
    CHECK_FMT("-42", "%d", -42);
    CHECK_FMT("-2147483648", "%d", (int)(-2147483647 - 1));
    CHECK_FMT("4294967295", "%u", 0xFFFFFFFFU);
    CHECK_FMT("18446744073709551615", "%llu", 0xFFFFFFFFFFFFFFFFULL);
    CHECK_FMT("-9223372036854775807", "%lld", -9223372036854775807LL);
    CHECK_FMT("123456", "%lu", 123456UL);
    CHECK_FMT("77", "%zu", (size_t)77);
}

static void test_printf_hex_and_padding(void)
{
    CHECK_FMT("ff", "%x", 255U);
    CHECK_FMT("00FF", "%04X", 255U);
    CHECK_FMT("   7", "%4d", 7);
    CHECK_FMT("7   |", "%-4d|", 7);
    CHECK_FMT("-007", "%04d", -7);
    CHECK_FMT("DEADBEEF", "%08lX", 0xDEADBEEFUL);
    CHECK_FMT("  5", "%*d", 3, 5);
}

static void test_printf_strings_chars(void)
{
    CHECK_FMT("abc", "%s", "abc");
    CHECK_FMT("ab", "%.2s", "abcdef");
    CHECK_FMT("ab", "%.*s", 2, "abcdef");
    CHECK_FMT("  hi", "%4s", "hi");
    CHECK_FMT("hi  |", "%-4s|", "hi");
    CHECK_FMT("(null)", "%s", (const char *)NULL);
    CHECK_FMT("x", "%c", 'x');
    CHECK_FMT("100%", "100%%");
}

static void test_printf_truncation_follows_c99(void)
{
    char b[6];
    int n = tp_snprintf(b, sizeof b, "hello world");
    TEST_ASSERT_EQ(n, 11);              /* would-be length, like C99 snprintf */
    TEST_ASSERT(strcmp(b, "hello") == 0);  /* truncated and NUL-terminated */
    n = tp_snprintf(NULL, 0U, "%d", 12345);
    TEST_ASSERT_EQ(n, 5);               /* size query with no buffer */
}

void suite_tiny_printf(void);
void suite_tiny_printf(void)
{
    RUN_TEST(test_printf_integers);
    RUN_TEST(test_printf_hex_and_padding);
    RUN_TEST(test_printf_strings_chars);
    RUN_TEST(test_printf_truncation_follows_c99);
}
