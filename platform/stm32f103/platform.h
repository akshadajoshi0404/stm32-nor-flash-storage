/**
 * @file    platform.h
 * @brief   Platform services: clock tree and stack usage measurement.
 */
#ifndef PLATFORM_H
#define PLATFORM_H

#include <stdbool.h>
#include <stdint.h>

/* CMSIS-style global: the current core clock in Hz. */
extern uint32_t SystemCoreClock;

/**
 * Configure the clock tree for 72 MHz:
 *   HSE 8 MHz crystal -> PLL x9 -> SYSCLK 72 MHz, AHB 72, APB1 36, APB2 72.
 * Falls back to HSI/2 x16 = 64 MHz if the crystal does not start.
 * @return true when running from the external crystal.
 */
bool system_clock_init(void);

bool     clock_hse_ok(void);
uint32_t clock_pclk1_hz(void);   /* APB1: USART2/3, SPI2, TIM2-4 */
uint32_t clock_pclk2_hz(void);   /* APB2: USART1, SPI1, GPIO    */

/* Stack high-water-mark measurement (stack painted in Reset_Handler). */
uint32_t stack_unused_bytes(void);
uint32_t stack_total_bytes(void);

#endif /* PLATFORM_H */
