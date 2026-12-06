/**
 * @file    main.c
 * @brief   Bring-up sequence and super-loop.
 *
 * Init order matters:
 *   clock -> SysTick (timeouts need it) -> DWT (us delays) -> fault traps ->
 *   LED/UART (so every later step can report errors) -> SPI -> flash -> KV.
 */
#include "app.h"
#include "board.h"
#include "console.h"
#include "cli.h"
#include "dwt.h"
#include "fault.h"
#include "gpio.h"
#include "nor_flash_w25q.h"
#include "platform.h"
#include "spi.h"
#include "stm32f103.h"
#include "systick.h"
#include "uart.h"
#include "w25q_port.h"

w25q_t      g_flash;
nor_flash_t g_kv_part;
kv_t        g_kv;
bool        g_flash_ok;
bool        g_kv_ok;
const char *g_reset_cause = "unknown";

static const char *read_reset_cause(void)
{
    uint32_t csr = RCC->CSR;
    RCC->CSR |= RCC_CSR_RMVF;   /* flags are sticky until cleared */
    if (csr & RCC_CSR_LPWRRSTF) return "low-power";
    if (csr & RCC_CSR_WWDGRSTF) return "window watchdog";
    if (csr & RCC_CSR_IWDGRSTF) return "independent watchdog";
    if (csr & RCC_CSR_SFTRSTF)  return "software (SYSRESETREQ)";
    if (csr & RCC_CSR_PORRSTF)  return "power-on";   /* POR also sets PINRSTF */
    if (csr & RCC_CSR_PINRSTF)  return "NRST pin";
    return "unknown";
}

static void flash_bringup(void)
{
    status_t st = w25q_init(&g_flash, &g_w25q_port_stm32);
    if (st != STATUS_OK) {
        con_printf("W25Q init FAILED: %s\n"
                   "  Check: PA4=/CS PA5=CLK PA6=DO PA7=DI, 3.3V, GND, /WP and /HOLD tied to 3.3V\n",
                   status_str(st));
        return;
    }
    g_flash_ok = true;
    con_printf("Flash: JEDEC %02X %04X, %lu KiB, SPI %lu Hz\n", g_flash.mfr_id, g_flash.dev_id,
               (unsigned long)(g_flash.capacity / 1024UL), (unsigned long)spi_get_speed());

    st = nor_flash_w25q_init(&g_kv_part, &g_flash, LAYOUT_KV_OFFSET, LAYOUT_KV_SIZE);
    if (st == STATUS_OK) {
        uint32_t t0 = systick_ms();
        st = kv_mount(&g_kv, &g_kv_part);
        if (st == STATUS_OK) {
            con_printf("KV store mounted in %lu ms: %lu keys", (unsigned long)(systick_ms() - t0),
                       (unsigned long)g_kv.index_count);
            if (g_kv.c.torn_records > 0U) {
                con_printf(", recovered from %lu torn write(s) (power loss)", (unsigned long)g_kv.c.torn_records);
            }
            con_printf("\n");
        }
    }
    if (st != STATUS_OK) {
        con_printf("KV mount failed: %s (try 'kv format')\n", status_str(st));
        return;
    }
    g_kv_ok = true;

    /* Persistent boot counter: the simplest proof that data survives resets
     * and power cycles. */
    uint32_t boots = 0U;
    size_t n = 0U;
    if (kv_get(&g_kv, "boot_count", &boots, sizeof boots, &n) != STATUS_OK || n != sizeof boots) {
        boots = 0U;
    }
    boots++;
    if (kv_set(&g_kv, "boot_count", &boots, sizeof boots) == STATUS_OK) {
        con_printf("Boot count: %lu (stored in external flash)\n", (unsigned long)boots);
    }
}

int main(void)
{
    (void)system_clock_init();
    systick_init(SystemCoreClock);
    (void)dwt_init();
    fault_init();
    g_reset_cause = read_reset_cause();

    RCC->APB2ENR |= RCC_APB2ENR_IOPCEN;
    gpio_set(LED_PORT, LED_PIN);                           /* LED off (active low) */
    gpio_config(LED_PORT, LED_PIN, GPIO_MODE_OUT_PP_2MHZ); /* PC13: 2 MHz max per datasheet */

    uart_init(CONSOLE_BAUD);
    __enable_irq();

    con_printf("\n\n=== STM32F103 + W25Q128JV storage stack ===\n");
    con_printf("SYSCLK %lu MHz (%s), reset: %s\n", (unsigned long)(SystemCoreClock / 1000000UL),
               clock_hse_ok() ? "HSE" : "HSI fallback", g_reset_cause);

    (void)spi_init(FLASH_SPI_MAX_HZ);
    flash_bringup();

    app_register_commands();   /* prints the first prompt */

    uint32_t last_blink = systick_ms();
    for (;;) {
        cli_poll();
        if (systick_elapsed(last_blink, g_flash_ok ? 500U : 100U)) {   /* fast blink = error */
            last_blink = systick_ms();
            gpio_toggle(LED_PORT, LED_PIN);
        }
        __WFI();   /* sleep until SysTick (1 ms) or a UART byte wakes us */
    }
}
