#include "test_framework.h"
#include <stdio.h>
#include <string.h>
#include <time.h>

static const char *s_filter;
static int  s_run, s_failed;
static bool s_cur_failed;

void test_set_filter(const char *substring) { s_filter = substring; }
bool test_current_failed(void) { return s_cur_failed; }

void test_run(const char *name, test_fn_t fn)
{
    if (s_filter != NULL && strstr(name, s_filter) == NULL) {
        return;
    }
    s_cur_failed = false;
    clock_t t0 = clock();
    fn();
    double ms = 1000.0 * (double)(clock() - t0) / CLOCKS_PER_SEC;
    s_run++;
    if (s_cur_failed) {
        s_failed++;
    }
    printf("[%s] %-52s %7.1f ms\n", s_cur_failed ? "FAIL" : " OK ", name, ms);
    fflush(stdout);
}

int test_summary(void)
{
    printf("\n%d test(s), %d failed\n", s_run, s_failed);
    if (s_run == 0) {
        printf("No test matched the filter.\n");
        return 2;
    }
    return (s_failed == 0) ? 0 : 1;
}

void test_fail(const char *file, int line, const char *msg)
{
    s_cur_failed = true;
    printf("    %s:%d: assertion failed: %s\n", file, line, msg);
}

void test_fail_eq(const char *file, int line, const char *a, const char *b, long long va, long long vb)
{
    s_cur_failed = true;
    printf("    %s:%d: expected %s == %s, got %lld vs %lld\n", file, line, a, b, va, vb);
}

void test_fail_status(const char *file, int line, const char *expr, status_t st)
{
    s_cur_failed = true;
    printf("    %s:%d: %s returned %s (%d)\n", file, line, expr, status_str(st), (int)st);
}
