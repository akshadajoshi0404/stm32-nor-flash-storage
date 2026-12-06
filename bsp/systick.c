#include "systick.h"
#include "board.h"
#include "stm32f103.h"

/* volatile: written in the ISR, read in main context. Without it the
 * compiler may keep the value in a register and a delay loop never ends.
 * A 32-bit aligned read is a single LDR on Cortex-M3, hence atomic:
 * no interrupt masking is needed to read it. */
static volatile uint32_t s_ms;

void SysTick_Handler(void);
void SysTick_Handler(void)
{
    s_ms++;
}

void systick_init(uint32_t core_hz)
{
    SysTick->LOAD = (core_hz / 1000U) - 1U;   /* 24-bit reload: 71999 at 72 MHz */
    SysTick->VAL  = 0U;
    SCB->SHP[11]  = (uint8_t)(IRQ_PRIO_SYSTICK << 4);   /* SysTick = exception 15 */
    SysTick->CTRL = SysTick_CTRL_CLKSOURCE | SysTick_CTRL_TICKINT | SysTick_CTRL_ENABLE;
}

uint32_t systick_ms(void)
{
    return s_ms;
}

void systick_delay_ms(uint32_t ms)
{
    uint32_t start = s_ms;
    /* "<=" so that delay_ms(1) waits at least one full tick period. */
    while ((uint32_t)(s_ms - start) <= ms) {
        __WFI();   /* sleep until the next interrupt (SysTick wakes us each ms) */
    }
}
