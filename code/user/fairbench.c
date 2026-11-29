#include <ulib.h>
#include <stdio.h>
#define JOBS 5
static int pids[JOBS], results[JOBS];
int main(void) {
    unsigned int release = gettime_msec() + 300, deadline = release + 2000;
    for (int i = 0; i < JOBS; i++) {
        int pid = fork(); assert(pid >= 0);
        if (pid == 0) {
            lab6_setpriority(i + 1);
            unsigned int now = gettime_msec(); if (now < release) sleep(release - now);
            unsigned int cpu = getcputime_msec(); volatile unsigned long work = 1;
            while (gettime_msec() < deadline)
                for (int k = 0; k < 100; k++) work = work * 1664525UL + 1013904223UL;
            exit((int)(getcputime_msec() - cpu));
        }
        pids[i] = pid;
    }
    for (int i = 0; i < JOBS; i++) assert(waitpid(pids[i], &results[i]) == 0);
    for (int i = 0; i < JOBS; i++) {
        assert(results[i] > 0);
        cprintf("FAIR weight=%d cpu_ms=%d\n", i + 1, results[i]);
    }
    cprintf("fairbench PASS\n"); return 0;
}
