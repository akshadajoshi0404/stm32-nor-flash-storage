/**
 * Host test runner.
 *   host_tests              run everything
 *   host_tests power_loss   run only tests whose name contains "power_loss"
 */
#include <stdio.h>
#include "test_framework.h"

void suite_crc32(void);
void suite_ring_buffer(void);
void suite_tiny_printf(void);
void suite_w25q(void);
void suite_kvstore(void);
void suite_power_loss(void);

int main(int argc, char **argv)
{
    if (argc > 1) {
        test_set_filter(argv[1]);
    }
    printf("STM32 NOR storage stack - host tests\n\n");
    suite_crc32();
    suite_ring_buffer();
    suite_tiny_printf();
    suite_w25q();
    suite_kvstore();
    suite_power_loss();
    return test_summary();
}
