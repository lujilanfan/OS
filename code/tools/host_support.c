/* Host tests link the actual scheduler C files, not a Python reimplementation. */
#include <defs.h>
#include <stdarg.h>
#include <proc.h>
extern int printf(const char *, ...);
extern int vprintf(const char *, va_list);
extern void abort(void) __attribute__((noreturn));
uint64_t host_now;
struct proc_struct *current, *idleproc, *initproc;
uint64_t sched_clock(void) { return host_now; }
int cprintf(const char *fmt, ...) {
    va_list ap; va_start(ap, fmt); int n = vprintf(fmt, ap); va_end(ap); return n;
}
void __panic(const char *file, int line, const char *fmt, ...) {
    printf("FAIL %s:%d: ", file, line);
    va_list ap; va_start(ap, fmt); vprintf(fmt, ap); va_end(ap);
    printf("\n"); abort();
}
void __warn(const char *file, int line, const char *fmt, ...) {
    va_list ap; va_start(ap, fmt); vprintf(fmt, ap); va_end(ap);
}
