/**
 * @file syscalls_gcc.c
 * @brief newlib syscall stubs + _write retarget for the GCC build.
 *
 * The Keil project retargets printf through fputc() in bsp_uart_fifo.c.
 * newlib's printf calls _write(), so forward that to the same fputc path.
 */
#include <errno.h>
#include <stddef.h>
#include <stdio.h>
#include <sys/stat.h>
#include <sys/types.h>

extern char __heap_start;
extern char __heap_end;

static char *s_heap_end;

void *_sbrk(ptrdiff_t incr)
{
    char *prev;
    char *limit = &__heap_end;

    if (s_heap_end == NULL) {
        s_heap_end = &__heap_start;
    }
    prev = s_heap_end;
    if (s_heap_end + incr > limit) {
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
