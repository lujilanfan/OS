#include <ulib.h>
#include <stdio.h>
#include <error.h>
int main(void) {
    unsigned int start = gettime_msec();
    sleep(30); assert(gettime_msec() >= start + 30);
    int pid = fork(); assert(pid >= 0);
    if (pid == 0) { sleep(100); panic("killed sleeper resumed"); }
    sleep(20); assert(kill(pid) == 0);
    int code = 0; assert(waitpid(pid, &code) == 0 && code == -E_KILLED);
    sleep(120); /* Pass the canceled timer deadline after its PCB was reclaimed. */
    sleep(0); cprintf("sleeptest: wake/kill/cancel/reap PASS\n"); return 0;
}
