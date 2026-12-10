/**
 * @file hardfault_gcc.c
 * @brief GCC replacement for the Keil SEGGER HardFaultHandler.S entry.
 *
 * The Keil project pulls the fault entry from SEGGER's ARMCC assembly.
 * GCC cannot assemble that file, so provide the same entry in C: pick the
 * active stack (MSP/PSP) and call the SEGGER C dumper.
 */
#include <stdint.h>

extern void HardFaultHandler(unsigned int *pStack);

__attribute__((naked)) void HardFault_Handler(void)
{
    __asm volatile(
        "tst lr, #4        \n"
        "ite eq            \n"
        "mrseq r0, msp     \n"
        "mrsne r0, psp     \n"
        "b HardFaultHandler\n");
}

/* GCC startup only zeroes .bss in DTCM.  The DSO places large buffers in
 * .RAM_D1/.RAM_D2/.RAM_D3 (Keil scatter treats them as ZI); zero them before
 * main() via a constructor. */
extern uint32_t __ram_d1_start[];
extern uint32_t __ram_d1_end[];
extern uint32_t __ram_d2_start[];
extern uint32_t __ram_d2_end[];
extern uint32_t __ram_d3_start[];
extern uint32_t __ram_d3_end[];

static void zero_words(uint32_t *start, uint32_t *end)
{
    while (start < end) {
        *start++ = 0u;
    }
}

__attribute__((constructor)) static void appendix_zero_ram_regions(void)
{
    zero_words(__ram_d1_start, __ram_d1_end);
    zero_words(__ram_d2_start, __ram_d2_end);
    zero_words(__ram_d3_start, __ram_d3_end);
}
