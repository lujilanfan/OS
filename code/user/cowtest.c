#include <ulib.h>
#include <stdio.h>
#include <error.h>

static volatile unsigned char data[3][4096] __attribute__((aligned(4096)));
static const char readonly[] = "readonly-mapping";

int main(void)
{
    data[0][0] = 11;
    data[1][0] = 22;
    data[2][0] = 33;
    int pid = fork();
    assert(pid >= 0);
    if (pid == 0) {
        data[0][0] = 44;
        assert(data[1][0] == 22);
        int nested = fork();
        assert(nested >= 0);
        if (nested == 0) {
            data[0][0] = 55;
            data[2][0] = 66;
            exit(17);
        }
        // wait 的内核写回也必须解除 COW，不能污染最初父进程的数据页。
        assert(waitpid(nested, (int *)&data[1][0]) == 0);
        assert(*(volatile int *)&data[1][0] == 17);
        assert(data[0][0] == 44 && data[2][0] == 33);
        exit(23);
    }
    int status;
    assert(waitpid(pid, &status) == 0 && status == 23);
    assert(data[0][0] == 11 && data[1][0] == 22 && data[2][0] == 33);
    data[0][0] = 77; // 其他映射已经退出，触发 ref=1 恢复写权限。
    pid = fork();
    assert(pid >= 0);
    if (pid == 0) {
        *(volatile char *)readonly = 'X';
        panic("readonly write was accepted");
    }
    assert(waitpid(pid, &status) == 0 && status == -E_KILLED);
    assert(readonly[0] == 'r');
    cprintf("cowtest pass: nested fork, kernel copyout, isolation, readonly protection.\n");
    return 0;
}
