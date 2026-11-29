#include <ulib.h>
#include <stdio.h>

#define JOBS 5
static const unsigned int bursts[JOBS] = {300, 30, 60, 20, 90};
static int pids[JOBS], results[JOBS];
int main(void) {
    unsigned int release = gettime_msec() + 300;
    for (int i = 0; i < JOBS; i++) {
        int pid = fork(); assert(pid >= 0);
        if (pid == 0) {
            lab6_setpriority(i + 1); assert(setburst_msec(bursts[i]) == 0);
            unsigned int now = gettime_msec();
            if (now < release) sleep(release - now);
            unsigned int first = gettime_msec(), cpu = getcputime_msec();
            volatile unsigned long work = 1;
            unsigned int service;
            while ((service = getcputime_msec() - cpu) < bursts[i]) {
                for (int k = 0; k < 100; k++) work = work * 1664525UL + 1013904223UL;
            }
            unsigned int response = first - release, turnaround = gettime_msec() - release;
            assert(response < 1024 && turnaround < 1024 && service < 1024);
            exit((int)(response | (turnaround << 10) | (service << 20)));
        }
        pids[i] = pid;
    }
    for (int i = 0; i < JOBS; i++) assert(waitpid(pids[i], &results[i]) == 0);
    for (int i = 0; i < JOBS; i++) {
        unsigned int value = (unsigned int)results[i];
        unsigned int response = value & 1023, turnaround = (value >> 10) & 1023;
        unsigned int cpu = (value >> 20) & 1023;
        assert(cpu >= bursts[i]);
        cprintf("BENCH job=%d burst_ms=%u response_ms=%u turnaround_ms=%u cpu_ms=%u\n",
                i, bursts[i], response, turnaround, cpu);
    }
    cprintf("schedbench PASS\n"); return 0;
}
