/**
 * @file    fault.c
 * @brief   Crash reporting for HardFault / MemManage / BusFault / UsageFault.
 *
 * On exception entry the core automatically pushes 8 registers onto the
 * stack that was active (MSP or PSP):
 *
 *     SP+0x00 R0   SP+0x04 R1   SP+0x08 R2   SP+0x0C R3
 *     SP+0x10 R12  SP+0x14 LR   SP+0x18 PC   SP+0x1C xPSR
 *
 * The stacked PC is the instruction that faulted (for precise faults).
 * Bit 2 of the EXC_RETURN value in LR says which stack was in use.
 *
 * Look the PC up in the .map file or with:
 *     arm-none-eabi-addr2line -e build/fw-debug/nor_storage.elf 0x0800xxxx
 *
 * Production note: a stack overflow can itself cause the fault; a robust
 * handler would switch to a reserved stack first. This one keeps its own
 * stack use minimal (no printf, no large locals) instead.
 */
#include <stdint.h>
#include "fault.h"
#include "stm32f103.h"
#include "uart.h"

void fault_init(void)
{
    SCB->CCR   |= SCB_CCR_DIV_0_TRP;
    SCB->SHCSR |= SCB_SHCSR_MEMFAULTENA | SCB_SHCSR_BUSFAULTENA | SCB_SHCSR_USGFAULTENA;
}

static void put_hex(const char *label, uint32_t v)
{
    static const char hex[] = "0123456789ABCDEF";
    uart_puts(label);
    uart_puts("0x");
    for (int shift = 28; shift >= 0; shift -= 4) {
        uart_putc(hex[(v >> shift) & 0xFU]);
    }
    uart_puts("\n");
}

static void put_flag(uint32_t reg, uint32_t bit, const char *name)
{
    if (reg & (1UL << bit)) {
        uart_puts("  - ");
        uart_puts(name);
        uart_puts("\n");
    }
}

/* Called from the naked entry stub below with r0 = stacked frame, r1 = EXC_RETURN. */
void fault_report(const uint32_t *frame, uint32_t exc_return) __attribute__((used, noreturn));
void fault_report(const uint32_t *frame, uint32_t exc_return)
{
    static const char *const names[] = { "?", "?", "?", "HardFault", "MemManage", "BusFault", "UsageFault" };
    uint32_t ipsr;
    __asm volatile ("mrs %0, ipsr" : "=r" (ipsr));
    uint32_t cfsr = SCB->CFSR;
    uint32_t hfsr = SCB->HFSR;

    uart_puts("\n\n*** FAULT: ");
    uart_puts((ipsr >= 3U && ipsr <= 6U) ? names[ipsr] : "unknown");
    uart_puts(" ***\n");
    put_hex("PC   = ", frame[6]);
    put_hex("LR   = ", frame[5]);
    put_hex("xPSR = ", frame[7]);
    put_hex("R0   = ", frame[0]);
    put_hex("R1   = ", frame[1]);
    put_hex("R2   = ", frame[2]);
    put_hex("R3   = ", frame[3]);
    put_hex("R12  = ", frame[4]);
    put_hex("SP   = ", (uint32_t)(uintptr_t)frame);
    put_hex("EXC_RETURN = ", exc_return);
    put_hex("CFSR = ", cfsr);
    put_hex("HFSR = ", hfsr);

    /* MMFSR (bits 0-7) */
    put_flag(cfsr, 0,  "IACCVIOL: instruction access violation");
    put_flag(cfsr, 1,  "DACCVIOL: data access violation");
    put_flag(cfsr, 3,  "MUNSTKERR: MemManage on exception return");
    put_flag(cfsr, 4,  "MSTKERR: MemManage on exception entry (stack overflow?)");
    if (cfsr & (1UL << 7)) put_hex("  MMFAR = ", SCB->MMFAR);
    /* BFSR (bits 8-15) */
    put_flag(cfsr, 8,  "IBUSERR: instruction bus error");
    put_flag(cfsr, 9,  "PRECISERR: precise data bus error (BFAR valid)");
    put_flag(cfsr, 10, "IMPRECISERR: imprecise bus error (write buffer: PC is AFTER the culprit)");
    put_flag(cfsr, 11, "UNSTKERR: bus fault on exception return");
    put_flag(cfsr, 12, "STKERR: bus fault on exception entry (stack overflow?)");
    if (cfsr & (1UL << 15)) put_hex("  BFAR = ", SCB->BFAR);
    /* UFSR (bits 16-31) */
    put_flag(cfsr, 16, "UNDEFINSTR: undefined instruction");
    put_flag(cfsr, 17, "INVSTATE: invalid state (branch to address with bit0 = 0?)");
    put_flag(cfsr, 18, "INVPC: invalid EXC_RETURN");
    put_flag(cfsr, 19, "NOCP: coprocessor access");
    put_flag(cfsr, 24, "UNALIGNED: unaligned access trap");
    put_flag(cfsr, 25, "DIVBYZERO: integer divide by zero");
    put_flag(hfsr, 30, "FORCED: escalated from a configurable fault");
    put_flag(hfsr, 1,  "VECTTBL: vector table read error");

    if (CoreDebug->DHCSR & CoreDebug_DHCSR_C_DEBUGEN) {
        __BKPT();   /* debugger attached: stop here so the call stack can be inspected */
    }
    uart_puts("Resetting...\n");
    for (volatile uint32_t i = 0; i < 2000000UL; i++) { }   /* let the UART drain */
    NVIC_SystemReset();
    for (;;) { }
}

/* Naked: no compiler prologue, so SP still points at the exception frame. */
void HardFault_Handler(void) __attribute__((naked));
void HardFault_Handler(void)
{
    __asm volatile (
        "tst   lr, #4        \n"   /* EXC_RETURN bit2: 0 = MSP, 1 = PSP */
        "ite   eq            \n"
        "mrseq r0, msp       \n"
        "mrsne r0, psp       \n"
        "mov   r1, lr        \n"
        "b     fault_report  \n");
}

void MemManage_Handler(void)  __attribute__((alias("HardFault_Handler")));
void BusFault_Handler(void)   __attribute__((alias("HardFault_Handler")));
void UsageFault_Handler(void) __attribute__((alias("HardFault_Handler")));
