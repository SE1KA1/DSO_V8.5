/*
 * GCC linker script for the DSO appendix (mirrors Project/MDK-ARM(uV5)/
 * stm32-v7.sct).
 *
 * FLASH 2 MB @0x08000000, DTCM 128 KB @0x20000000 (default .data/.bss),
 * AXI SRAM 512 KB @0x24000000 (.RAM_D1), D2 SRAM 288 KB @0x30000000
 * (.RAM_D2), D3 SRAM 64 KB @0x38000000 (.RAM_D3).
 *
 * .RAM_D1/2/3 are NOLOAD; User/bsp/hardfault_gcc.c zeroes them from a
 * constructor so the C statics keep their zero-initialised semantics.
 */
ENTRY(Reset_Handler)

MEMORY
{
    FLASH    (rx)  : ORIGIN = 0x08000000, LENGTH = 2048K
    DTCMRAM  (rwx) : ORIGIN = 0x20000000, LENGTH = 128K
    AXI_SRAM (rwx) : ORIGIN = 0x24000000, LENGTH = 512K
    D2_SRAM  (rwx) : ORIGIN = 0x30000000, LENGTH = 288K
    D3_SRAM  (rwx) : ORIGIN = 0x38000000, LENGTH = 64K
}

_estack = ORIGIN(DTCMRAM) + LENGTH(DTCMRAM);

SECTIONS
{
    .isr_vector :
    {
        . = ALIGN(4);
        KEEP(*(.isr_vector))
        . = ALIGN(4);
    } >FLASH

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
    } >FLASH

    .rodata :
    {
        . = ALIGN(4);
        *(.rodata)
        *(.rodata*)
        . = ALIGN(4);
    } >FLASH

    .ARM.extab :
    {
        *(.ARM.extab* .gnu.linkonce.armextab.*)
    } >FLASH

    .ARM.exidx :
    {
        __exidx_start = .;
        *(.ARM.exidx*)
        __exidx_end = .;
    } >FLASH

    .preinit_array :
    {
        PROVIDE_HIDDEN(__preinit_array_start = .);
        KEEP(*(.preinit_array*))
        PROVIDE_HIDDEN(__preinit_array_end = .);
    } >FLASH

    .init_array :
    {
        PROVIDE_HIDDEN(__init_array_start = .);
        KEEP(*(SORT(.init_array.*)))
        KEEP(*(.init_array*))
        PROVIDE_HIDDEN(__init_array_end = .);
    } >FLASH

    .fini_array :
    {
        PROVIDE_HIDDEN(__fini_array_start = .);
        KEEP(*(SORT(.fini_array.*)))
        KEEP(*(.fini_array*))
        PROVIDE_HIDDEN(__fini_array_end = .);
    } >FLASH

    _sidata = LOADADDR(.data);

    .data :
    {
        . = ALIGN(4);
        _sdata = .;
        *(.data)
        *(.data*)
        . = ALIGN(4);
        _edata = .;
    } >DTCMRAM AT>FLASH

    .bss :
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
        . = ALIGN(8);
        _end = .;
    } >AXI_SRAM

    /* newlib heap: keep it in DTCM, away from the .RAM_D1 buffers in AXI. */
    .heap (NOLOAD) :
    {
        . = ALIGN(8);
        __heap_start = .;
        . = . + 0x8000;          /* 32 KB */
        __heap_end = .;
    } >DTCMRAM

    .ram_d1 (NOLOAD) :
    {
        . = ALIGN(32);
        __ram_d1_start = .;
        *(.RAM_D1)
        *(.RAM_D1*)
        . = ALIGN(4);
        __ram_d1_end = .;
    } >AXI_SRAM

    .ram_d2 (NOLOAD) :
    {
        . = ALIGN(32);
        __ram_d2_start = .;
        *(.RAM_D2)
        *(.RAM_D2*)
        . = ALIGN(4);
        __ram_d2_end = .;
    } >D2_SRAM

    .ram_d3 (NOLOAD) :
    {
        . = ALIGN(32);
        __ram_d3_start = .;
        *(.RAM_D3)
        *(.RAM_D3*)
        . = ALIGN(4);
        __ram_d3_end = .;
    } >D3_SRAM

    .ARM.attributes 0 : { *(.ARM.attributes) }
}
