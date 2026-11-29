#include <ulib.h>
#include <stdio.h>
static int pids[2], results[2];
int main(void) {
    unsigned int release = gettime_msec() + 300, deadline = release + 2000;
    for (int i = 0; i < 2; i++) {
        int pid = fork(); assert(pid >= 0);
        if (pid == 0) {
            lab6_setpriority(1);
            unsigned int now = gettime_msec(); if (now < release) sleep(release-now);
            unsigned int start = getcputime_msec(), last = start;
            volatile unsigned long work = 1;
            while (gettime_msec() < deadline) {
                for (int k = 0; k < 100; k++) work = work * 1664525UL + 1013904223UL;
                if (i == 0 && getcputime_msec() - last >= 1) { last = getcputime_msec(); yield(); }
            }
            exit((int)(getcputime_msec()-start));
        }
        pids[i] = pid;
    }
    for (int i = 0; i < 2; i++) assert(waitpid(pids[i], &results[i]) == 0);
    for (int i = 0; i < 2; i++) {
        assert(results[i] > 0);
        cprintf("YIELD worker=%d cpu_ms=%d\n", i, results[i]);
    }
    cprintf("yieldbench PASS\n"); return 0;
}
