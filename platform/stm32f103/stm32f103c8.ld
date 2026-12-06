/* =============================================================================
 *  Linker script: STM32F103C8 ("Blue Pill") - 64 KiB flash, 20 KiB SRAM
 *
 *  The linker script answers two questions:
 *    1. WHERE does each section live? (MEMORY + "> REGION")
 *    2. WHERE is it LOADED from vs where does it RUN? (".data ... > RAM AT> FLASH")
 *
 *  .text/.rodata  : code + constants, executed/read directly from flash
 *  .data          : initialised globals. Initial values are stored in flash
 *                   (LMA) and copied to RAM (VMA) by Reset_Handler.
 *  .bss           : zero-initialised globals, cleared by Reset_Handler.
 *  stack          : grows DOWN from the top of RAM (_estack).
 *
 *  Many C8 chips really have 128 KiB of flash, but only 64 KiB is guaranteed
 *  by the datasheet, so that is all we use.
 * ============================================================================= */

ENTRY(Reset_Handler)   /* tells the debugger/ELF where execution starts */

MEMORY
{
  FLASH (rx)  : ORIGIN = 0x08000000, LENGTH = 64K
  RAM   (rwx) : ORIGIN = 0x20000000, LENGTH = 20K
}

/* Initial stack pointer = end of RAM. Cortex-M stacks are full-descending
 * and AAPCS requires 8-byte alignment at function boundaries (0x20005000 is). */
_estack = ORIGIN(RAM) + LENGTH(RAM);

/* We use no heap. Reserve at least this much for the stack: if .data + .bss
 * grow so large that less than 2 KiB remain, the LINK fails instead of the
 * stack silently overwriting globals at run time. */
_min_stack_size = 0x800;

SECTIONS
{
  /* Vector table must be first: the core reads SP from 0x08000000 and the
   * reset vector from 0x08000004 (flash is aliased at 0x00000000 at boot). */
  .isr_vector :
  {
    . = ALIGN(4);
    KEEP(*(.isr_vector))   /* KEEP: never garbage-collect, nothing "calls" it */
    . = ALIGN(4);
  } > FLASH

  .text :
  {
    . = ALIGN(4);
    *(.text)
    *(.text*)
    *(.glue_7)
    *(.glue_7t)
    *(.eh_frame)
    KEEP(*(.init))
    KEEP(*(.fini))
    . = ALIGN(4);
    _etext = .;
  } > FLASH

  .rodata :
  {
    . = ALIGN(4);
    *(.rodata)
    *(.rodata*)
    . = ALIGN(4);
  } > FLASH

  .ARM.extab : { *(.ARM.extab* .gnu.linkonce.armextab.*) } > FLASH
  .ARM :
  {
    __exidx_start = .;
    *(.ARM.exidx*)
    __exidx_end = .;
  } > FLASH

  .preinit_array :
  {
    PROVIDE_HIDDEN(__preinit_array_start = .);
    KEEP(*(.preinit_array*))
    PROVIDE_HIDDEN(__preinit_array_end = .);
  } > FLASH
  .init_array :
  {
    PROVIDE_HIDDEN(__init_array_start = .);
    KEEP(*(SORT(.init_array.*)))
    KEEP(*(.init_array*))
    PROVIDE_HIDDEN(__init_array_end = .);
  } > FLASH
  .fini_array :
  {
    PROVIDE_HIDDEN(__fini_array_start = .);
    KEEP(*(SORT(.fini_array.*)))
    KEEP(*(.fini_array*))
    PROVIDE_HIDDEN(__fini_array_end = .);
  } > FLASH

  /* Load address of .data initial values (in flash) */
  _sidata = LOADADDR(.data);

  .data :
  {
    . = ALIGN(4);
    _sdata = .;
    *(.data)
    *(.data*)
    . = ALIGN(4);
    _edata = .;
  } > RAM AT> FLASH      /* runs in RAM, stored in flash */

  .bss (NOLOAD) :
  {
    . = ALIGN(4);
    _sbss = .;
    __bss_start__ = _sbss;
    *(.bss)
    *(.bss*)
    *(COMMON)
    . = ALIGN(4);
    _ebss = .;
    __bss_end__ = _ebss;
  } > RAM

  /* Dummy section: only exists to make the link fail if the stack would not fit. */
  ._stack_reserve (NOLOAD) :
  {
    . = ALIGN(8);
    PROVIDE(end = .);    /* used by newlib's _sbrk if malloc is ever linked */
    PROVIDE(_end = .);
    . = . + _min_stack_size;
    . = ALIGN(8);
  } > RAM

  .ARM.attributes 0 : { *(.ARM.attributes) }
}
