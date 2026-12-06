/**
 * @file    test_framework.h
 * @brief   Minimal unit-test framework (no external dependency).
 *
 * Industry projects typically use Unity/CMock, GoogleTest or Ceedling; this
 * ~80-line version shows the idea: an assertion records the failure location
 * and returns from the test function, the runner counts results.
 */
#ifndef TEST_FRAMEWORK_H
#define TEST_FRAMEWORK_H

#include <stdbool.h>
#include <stddef.h>
#include "status.h"

typedef void (*test_fn_t)(void);

void test_set_filter(const char *substring);
void test_run(const char *name, test_fn_t fn);
int  test_summary(void);   /* returns process exit code */

void test_fail(const char *file, int line, const char *msg);
void test_fail_eq(const char *file, int line, const char *a, const char *b, long long va, long long vb);
void test_fail_status(const char *file, int line, const char *expr, status_t st);
bool test_current_failed(void);

#define RUN_TEST(fn) test_run(#fn, fn)

#define TEST_ASSERT(cond) \
    do { if (!(cond)) { test_fail(__FILE__, __LINE__, #cond); return; } } while (0)

#define TEST_ASSERT_EQ(a, b) \
    do { long long eq_lhs_ = (long long)(a), eq_rhs_ = (long long)(b); \
         if (eq_lhs_ != eq_rhs_) { test_fail_eq(__FILE__, __LINE__, #a, #b, eq_lhs_, eq_rhs_); return; } } while (0)

#define TEST_ASSERT_OK(expr) \
    do { status_t ok_st_ = (expr); \
         if (ok_st_ != STATUS_OK) { test_fail_status(__FILE__, __LINE__, #expr, ok_st_); return; } } while (0)

#define TEST_ASSERT_STATUS(expected, expr) TEST_ASSERT_EQ((int)(expr), (int)(expected))

#define TEST_ASSERT_MEM_EQ(a, b, n) \
    do { if (memcmp((a), (b), (n)) != 0) { test_fail(__FILE__, __LINE__, "memory differs: " #a " vs " #b); return; } } while (0)

#endif /* TEST_FRAMEWORK_H */
