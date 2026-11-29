#include <defs.h>
#include <syscall.h>
#include <stdio.h>
#include <ulib.h>
unsigned int gettime_msec(void) { return (unsigned int)sys_gettime(); }
void lab6_setpriority(uint32_t p) { sys_lab6_set_priority(p); }
unsigned int getcputime_msec(void) { return (unsigned int)sys_getcputime(); }
int setburst_msec(uint32_t ms) { return sys_setburst(ms); }
void sleep(unsigned int ms) { sys_sleep(ms); }

void
exit(int error_code) {
    sys_exit(error_code);
    cprintf("BUG: exit failed.\n");
    while (1);
}

int
fork(void) {
    return sys_fork();
}

int
wait(void) {
    return sys_wait(0, NULL);
}

int
waitpid(int pid, int *store) {
    return sys_wait(pid, store);
}

void
yield(void) {
    sys_yield();
}

int
kill(int pid) {
    return sys_kill(pid);
}

int
getpid(void) {
    return sys_getpid();
}

//print_pgdir - print the PDT&PT
void
print_pgdir(void) {
    sys_pgdir();
}
