/**
 * @file retarget_keil.c
 * @brief Keil ARMCC5 stdio retarget: avoid semihosting (BKPT 0xAB).
 *
 * The project uses the standard C library, and the existing fputc() in
 * bsp_uart_fifo.c routes printf output to USART1.  This file supplies the
 * no-semihosting library bookkeeping so that the C runtime does not call
 * _sys_open() (semihosting BKPT 0xAB) before main().
 */
#include <stdio.h>

#if defined(__CC_ARM)
#pragma import(__use_no_semihosting)

struct __FILE {
    int handle;
};

FILE __stdout;
FILE __stdin;

int ferror(FILE *f)
{
    (void)f;
    return 0;
}

void _ttywrch(int ch)
{
    (void)fputc(ch, &__stdout);
}

void _sys_exit(int return_code)
{
    (void)return_code;
    for (;;) {
    }
}
#endif
