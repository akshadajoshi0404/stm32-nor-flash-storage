/**
 * @file    startup_stm32f103.c
 * @brief   Vector table + Reset_Handler written in C (no assembly file).
 *
 * BOOT SEQUENCE OF A CORTEX-M3 (what happens before main):
 *   1. Hardware reads word 0 of the vector table -> loads it into MSP (stack).
 *   2. Hardware reads word 1 -> jumps to Reset_Handler (in Thumb mode).
 *   3. Reset_Handler (below) copies .data from flash to RAM, zeroes .bss,
 *      paints the stack for usage measurement, then calls main().
 *
 * This works in C because on Cortex-M the hardware itself sets up the stack
 * pointer before the first instruction runs - unlike older ARM7 cores, which
 * needed an assembly stub.
 */
#include <stdint.h>
#include "platform.h"

/* Symbols defined by the linker script (their ADDRESS is the value we need) */
extern uint32_t _estack;
extern uint32_t _sidata, _sdata, _edata;
extern uint32_t _sbss, _ebss;

int main(void);
void Reset_Handler(void);
void Default_Handler(void);

#define STACK_PAINT 0xA5A5A5A5UL

/* -------------------------------------------------------------------------
 * Default handler for every interrupt we do not implement.
 * "weak" means: if any other file defines a function with the same name,
 * that definition wins. This is how drivers "install" their ISRs.
 * If you land here in the debugger, read the IPSR register: its value is the
 * exception number (IRQn + 16) that had no handler.
 * ------------------------------------------------------------------------- */
void Default_Handler(void)
{
    for (;;) { }
}

#define WEAK_DEFAULT __attribute__((weak, alias("Default_Handler")))

void NMI_Handler(void)                WEAK_DEFAULT;
void HardFault_Handler(void)          WEAK_DEFAULT;
void MemManage_Handler(void)          WEAK_DEFAULT;
void BusFault_Handler(void)           WEAK_DEFAULT;
void UsageFault_Handler(void)         WEAK_DEFAULT;
void SVC_Handler(void)                WEAK_DEFAULT;
void DebugMon_Handler(void)           WEAK_DEFAULT;
void PendSV_Handler(void)             WEAK_DEFAULT;
void SysTick_Handler(void)            WEAK_DEFAULT;

void WWDG_IRQHandler(void)            WEAK_DEFAULT;
void PVD_IRQHandler(void)             WEAK_DEFAULT;
void TAMPER_IRQHandler(void)          WEAK_DEFAULT;
void RTC_IRQHandler(void)             WEAK_DEFAULT;
void FLASH_IRQHandler(void)           WEAK_DEFAULT;
void RCC_IRQHandler(void)             WEAK_DEFAULT;
void EXTI0_IRQHandler(void)           WEAK_DEFAULT;
void EXTI1_IRQHandler(void)           WEAK_DEFAULT;
void EXTI2_IRQHandler(void)           WEAK_DEFAULT;
void EXTI3_IRQHandler(void)           WEAK_DEFAULT;
void EXTI4_IRQHandler(void)           WEAK_DEFAULT;
void DMA1_Channel1_IRQHandler(void)   WEAK_DEFAULT;
void DMA1_Channel2_IRQHandler(void)   WEAK_DEFAULT;
void DMA1_Channel3_IRQHandler(void)   WEAK_DEFAULT;
void DMA1_Channel4_IRQHandler(void)   WEAK_DEFAULT;
void DMA1_Channel5_IRQHandler(void)   WEAK_DEFAULT;
void DMA1_Channel6_IRQHandler(void)   WEAK_DEFAULT;
void DMA1_Channel7_IRQHandler(void)   WEAK_DEFAULT;
void ADC1_2_IRQHandler(void)          WEAK_DEFAULT;
void USB_HP_CAN1_TX_IRQHandler(void)  WEAK_DEFAULT;
void USB_LP_CAN1_RX0_IRQHandler(void) WEAK_DEFAULT;
void CAN1_RX1_IRQHandler(void)        WEAK_DEFAULT;
void CAN1_SCE_IRQHandler(void)        WEAK_DEFAULT;
void EXTI9_5_IRQHandler(void)         WEAK_DEFAULT;
void TIM1_BRK_IRQHandler(void)        WEAK_DEFAULT;
void TIM1_UP_IRQHandler(void)         WEAK_DEFAULT;
void TIM1_TRG_COM_IRQHandler(void)    WEAK_DEFAULT;
void TIM1_CC_IRQHandler(void)         WEAK_DEFAULT;
void TIM2_IRQHandler(void)            WEAK_DEFAULT;
void TIM3_IRQHandler(void)            WEAK_DEFAULT;
void TIM4_IRQHandler(void)            WEAK_DEFAULT;
void I2C1_EV_IRQHandler(void)         WEAK_DEFAULT;
void I2C1_ER_IRQHandler(void)         WEAK_DEFAULT;
void I2C2_EV_IRQHandler(void)         WEAK_DEFAULT;
void I2C2_ER_IRQHandler(void)         WEAK_DEFAULT;
void SPI1_IRQHandler(void)            WEAK_DEFAULT;
void SPI2_IRQHandler(void)            WEAK_DEFAULT;
void USART1_IRQHandler(void)          WEAK_DEFAULT;
void USART2_IRQHandler(void)          WEAK_DEFAULT;
void USART3_IRQHandler(void)          WEAK_DEFAULT;
void EXTI15_10_IRQHandler(void)       WEAK_DEFAULT;
void RTC_Alarm_IRQHandler(void)       WEAK_DEFAULT;
void USBWakeUp_IRQHandler(void)       WEAK_DEFAULT;

typedef void (*isr_t)(void);

/* The vector table. The linker script places section .isr_vector at 0x08000000.
 * Order is fixed by hardware: 16 core exceptions, then 43 STM32F103 IRQs. */
__attribute__((section(".isr_vector"), used))
const isr_t g_vector_table[16 + 43] = {
    (isr_t)(&_estack),            /*  0: initial stack pointer */
    Reset_Handler,                /*  1 */
    NMI_Handler,                  /*  2 */
    HardFault_Handler,            /*  3 */
    MemManage_Handler,            /*  4 */
    BusFault_Handler,             /*  5 */
    UsageFault_Handler,           /*  6 */
    0, 0, 0, 0,                   /*  7-10 reserved */
    SVC_Handler,                  /* 11 */
    DebugMon_Handler,             /* 12 */
    0,                            /* 13 reserved */
    PendSV_Handler,               /* 14 */
    SysTick_Handler,              /* 15 */
    /* ---- external interrupts: IRQn 0.. ---- */
    WWDG_IRQHandler,              /*  0 */
    PVD_IRQHandler,               /*  1 */
    TAMPER_IRQHandler,            /*  2 */
    RTC_IRQHandler,               /*  3 */
    FLASH_IRQHandler,             /*  4 */
    RCC_IRQHandler,               /*  5 */
    EXTI0_IRQHandler,             /*  6 */
    EXTI1_IRQHandler,             /*  7 */
    EXTI2_IRQHandler,             /*  8 */
    EXTI3_IRQHandler,             /*  9 */
    EXTI4_IRQHandler,             /* 10 */
    DMA1_Channel1_IRQHandler,     /* 11 */
    DMA1_Channel2_IRQHandler,     /* 12  SPI1_RX */
    DMA1_Channel3_IRQHandler,     /* 13  SPI1_TX */
    DMA1_Channel4_IRQHandler,     /* 14 */
    DMA1_Channel5_IRQHandler,     /* 15 */
    DMA1_Channel6_IRQHandler,     /* 16 */
    DMA1_Channel7_IRQHandler,     /* 17 */
    ADC1_2_IRQHandler,            /* 18 */
    USB_HP_CAN1_TX_IRQHandler,    /* 19 */
    USB_LP_CAN1_RX0_IRQHandler,   /* 20 */
    CAN1_RX1_IRQHandler,          /* 21 */
    CAN1_SCE_IRQHandler,          /* 22 */
    EXTI9_5_IRQHandler,           /* 23 */
    TIM1_BRK_IRQHandler,          /* 24 */
    TIM1_UP_IRQHandler,           /* 25 */
    TIM1_TRG_COM_IRQHandler,      /* 26 */
    TIM1_CC_IRQHandler,           /* 27 */
    TIM2_IRQHandler,              /* 28 */
    TIM3_IRQHandler,              /* 29 */
    TIM4_IRQHandler,              /* 30 */
    I2C1_EV_IRQHandler,           /* 31 */
    I2C1_ER_IRQHandler,           /* 32 */
    I2C2_EV_IRQHandler,           /* 33 */
    I2C2_ER_IRQHandler,           /* 34 */
    SPI1_IRQHandler,              /* 35 */
    SPI2_IRQHandler,              /* 36 */
    USART1_IRQHandler,            /* 37 */
    USART2_IRQHandler,            /* 38 */
    USART3_IRQHandler,            /* 39 */
    EXTI15_10_IRQHandler,         /* 40 */
    RTC_Alarm_IRQHandler,         /* 41 */
    USBWakeUp_IRQHandler,         /* 42 */
};

void Reset_Handler(void)
{
    /* 1. Copy initialised data from flash (LMA) to RAM (VMA). */
    uint32_t *src = &_sidata;
    uint32_t *dst = &_sdata;
    while (dst < &_edata) {
        *dst++ = *src++;
    }

    /* 2. Zero .bss - the C standard promises globals without initialiser are 0. */
    for (dst = &_sbss; dst < &_ebss;) {
        *dst++ = 0U;
    }

    /* 3. Paint the free stack area with a known pattern. Later,
     *    stack_unused_bytes() scans for the first overwritten word to find the
     *    deepest point the stack ever reached (its "high-water mark"). */
    uint32_t sp;
    __asm volatile ("mov %0, sp" : "=r" (sp));
    for (dst = &_ebss; (uint32_t)dst < (sp - 64U); dst++) {
        *dst = STACK_PAINT;
    }

    /* 4. Run the application. main() should never return on bare metal. */
    (void)main();
    for (;;) { }
}

uint32_t stack_unused_bytes(void)
{
    const uint32_t *p = &_ebss;
    while (p < &_estack && *p == STACK_PAINT) {
        p++;
    }
    return (uint32_t)((uintptr_t)p - (uintptr_t)&_ebss);
}

uint32_t stack_total_bytes(void)
{
    return (uint32_t)((uintptr_t)&_estack - (uintptr_t)&_ebss);
}
