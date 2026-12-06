#include "dwt.h"
#include "platform.h"
#include "stm32f103.h"

static bool s_dwt_ok;

bool dwt_init(void)
{
    CoreDebug->DEMCR |= CoreDebug_DEMCR_TRCENA;   /* power up the DWT/ITM block */
    DWT->CYCCNT = 0U;
    DWT->CTRL  |= DWT_CTRL_CYCCNTENA;

    /* Some clone MCUs lack a working CYCCNT; detect it instead of hanging later. */
    uint32_t a = DWT->CYCCNT;
    for (volatile int i = 0; i < 16; i++) { }
    s_dwt_ok = (DWT->CYCCNT != a);
    return s_dwt_ok;
}

uint32_t dwt_cycles(void)
{
    return DWT->CYCCNT;
}

uint32_t dwt_cycles_to_us(uint32_t cycles)
{
    return cycles / (SystemCoreClock / 1000000U);
}

void dwt_delay_us(uint32_t us)
{
    if (s_dwt_ok) {
        uint32_t start = DWT->CYCCNT;
        uint32_t ticks = us * (SystemCoreClock / 1000000U);
        while ((uint32_t)(DWT->CYCCNT - start) < ticks) { }   /* wrap-safe */
    } else {
        /* Crude fallback: roughly 4+ cycles per iteration, errs on the long side. */
        for (volatile uint32_t n = us * (SystemCoreClock / 4000000U) + 1U; n > 0U; n--) { }
    }
}
