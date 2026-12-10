/**
 * @file gcc_glue.c
 * @brief newlib syscalls, _write retarget and RAM-section zeroing for GCC.
 *
 * The Keil scatter places .RAM_D2/.RAM_D3 as ZI and retargets printf via
 * fputc().  GCC needs explicit equivalents: a constructor zeroes the NOLOAD
 * RAM sections, and _write() forwards to the same fputc() UART path.
 */
#include <errno.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <sys/stat.h>
#include <sys/types.h>

extern char __heap_start;
extern char __heap_end;

extern uint32_t __ram_d2_start[];
extern uint32_t __ram_d2_end[];
extern uint32_t __ram_d3_start[];
extern uint32_t __ram_d3_end[];

static char *s_heap_end;

void *_sbrk(ptrdiff_t incr)
{
    char *prev;

    if (s_heap_end == NULL) {
        s_heap_end = &__heap_start;
    }
    prev = s_heap_end;
    if (s_heap_end + incr > &__heap_end) {
        errno = ENOMEM;
        return (void *)-1;
    }
    s_heap_end += incr;
    return prev;
}

int _close(int fd) { (void)fd; return -1; }

int _fstat(int fd, struct stat *st)
{
    (void)fd;
    if (st != NULL) {
        st->st_mode = S_IFCHR;
    }
    return 0;
}

int _isatty(int fd) { (void)fd; return 1; }

int _lseek(int fd, int ptr, int dir)
{
    (void)fd; (void)ptr; (void)dir;
    return 0;
}

int _read(int fd, char *ptr, int len)
{
    (void)fd; (void)ptr; (void)len;
    return 0;
}

int _write(int fd, char *ptr, int len)
{
    int i;

    (void)fd;
    for (i = 0; i < len; i++) {
        (void)fputc((int)ptr[i], (FILE *)0);
    }
    return len;
}

int _kill(int pid, int sig)
{
    (void)pid; (void)sig;
    errno = EINVAL;
    return -1;
}

int _getpid(void) { return 1; }

void _exit(int status)
{
    (void)status;
    for (;;) {
    }
}

static void zero_words(uint32_t *start, uint32_t *end)
{
    while (start < end) {
        *start++ = 0u;
    }
}

__attribute__((constructor)) static void zero_ram_sections(void)
{
    zero_words(__ram_d2_start, __ram_d2_end);
    zero_words(__ram_d3_start, __ram_d3_end);
}
