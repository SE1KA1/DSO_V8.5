/**
 * @file exp_syscalls.c
 * @brief Minimal newlib syscalls for GCC / STM32CubeIDE builds.
 *
 * _write() lives in bsp_uart.c so printf and direct UART output share one path.
 */
#include <errno.h>
#include <stddef.h>
#include <sys/stat.h>
#include <sys/types.h>

extern char _end;
extern char _estack;

static char *s_heap_end;

void *_sbrk(ptrdiff_t incr)
{
    char *prev;
    char *limit = &_estack - 0x1000;   /* keep 4 KB for the main stack */

    if (s_heap_end == NULL) {
        s_heap_end = &_end;
    }
    prev = s_heap_end;
    if (s_heap_end + incr > limit) {
        errno = ENOMEM;
        return (void *)-1;
    }
    s_heap_end += incr;
    return prev;
}

int _close(int fd)
{
    (void)fd;
    return -1;
}

int _fstat(int fd, struct stat *st)
{
    (void)fd;
    if (st != NULL) {
        st->st_mode = S_IFCHR;
    }
    return 0;
}

int _isatty(int fd)
{
    (void)fd;
    return 1;
}

int _lseek(int fd, int ptr, int dir)
{
    (void)fd;
    (void)ptr;
    (void)dir;
    return 0;
}

int _read(int fd, char *ptr, int len)
{
    (void)fd;
    (void)ptr;
    (void)len;
    return 0;
}

int _kill(int pid, int sig)
{
    (void)pid;
    (void)sig;
    errno = EINVAL;
    return -1;
}

int _getpid(void)
{
    return 1;
}

void _exit(int status)
{
    (void)status;
    for (;;) {
        /* newlib abort()/exit() end up here; the labs have no OS to return to. */
    }
}
