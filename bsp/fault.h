/**
 * @file    fault.h
 * @brief   Fault configuration and a HardFault handler that prints a crash report.
 */
#ifndef FAULT_H
#define FAULT_H

/* Enable separate MemManage/BusFault/UsageFault exceptions and trap integer
 * divide-by-zero (by default Cortex-M3 silently returns 0 for x/0!). */
void fault_init(void);

#endif /* FAULT_H */
