#include <unistd.h>
#include <proc.h>
#include <syscall.h>
#include <trap.h>
#include <stdio.h>
#include <pmm.h>
#include <assert.h>
#include <error.h>
#include <clock.h>
#include <sched.h>

// lab5 function1 2410764：参数解包后，由 do_* 统一维护资源与检查用户地址。
static int sys_exit(uint64_t arg[]) { return do_exit((int)arg[0]); }
static int sys_fork(uint64_t arg[]) { return do_fork(0, current->tf->gpr.sp, current->tf); }
static int sys_wait(uint64_t arg[]) { return do_wait((int)arg[0], (int *)arg[1]); }
static int sys_exec(uint64_t arg[]) {
    return do_execve((const char *)arg[0], arg[1], (unsigned char *)arg[2], arg[3]);
}
static int sys_yield(uint64_t arg[]) { return do_yield(); }
static int sys_kill(uint64_t arg[]) { return do_kill((int)arg[0]); }
static int sys_getpid(uint64_t arg[]) { return current->pid; }
static int sys_putc(uint64_t arg[]) { cputchar((int)arg[0]); return 0; }
static int sys_pgdir(uint64_t arg[]) { print_pgdir(); return 0; }
static int sys_gettime(uint64_t arg[]) { return (int)clock_msec(); }
static int sys_setpriority(uint64_t arg[]) { lab6_set_priority((uint32_t)arg[0]); return 0; }
static int sys_getcputime(uint64_t arg[]) { return (int)(sched_cpu_time() / (CLOCK_FREQ / 1000)); }
static int sys_setburst(uint64_t arg[]) { return sched_set_burst((uint32_t)arg[0]); }
static int sys_sleep(uint64_t arg[]) { return sched_sleep((uint32_t)arg[0]); }


static int (*syscalls[])(uint64_t arg[]) = {
    [SYS_exit]              sys_exit,
    [SYS_fork]              sys_fork,
    [SYS_wait]              sys_wait,
    [SYS_exec]              sys_exec,
    [SYS_yield]             sys_yield,
    [SYS_kill]              sys_kill,
    [SYS_getpid]            sys_getpid,
    [SYS_putc]              sys_putc,
    [SYS_pgdir]             sys_pgdir,
    [SYS_gettime]           sys_gettime,
    [SYS_sleep]             sys_sleep,
    [SYS_lab6_set_priority] sys_setpriority,
    [SYS_lab6_getcputime]    sys_getcputime,
    [SYS_lab6_set_burst]     sys_setburst,
};

#define NUM_SYSCALLS        ((sizeof(syscalls)) / (sizeof(syscalls[0])))

// lab5 function1 2410764：a0=调用号，a1-a5=参数，返回值按有符号机器字写回 a0。
void syscall(void)
{
    struct trapframe *tf = current->tf;
    uintptr_t num = tf->gpr.a0;
    uint64_t arg[5] = {tf->gpr.a1, tf->gpr.a2, tf->gpr.a3, tf->gpr.a4, tf->gpr.a5};
    int ret = -E_INVAL;
    if (num < NUM_SYSCALLS && syscalls[num] != NULL) ret = syscalls[num](arg);
    tf->gpr.a0 = (intptr_t)ret;
}
