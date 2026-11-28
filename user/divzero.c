#include <stdio.h>
#include <ulib.h>

int zero;

int
main(void) {
    // C 的除零属于未定义行为；直接测试 RISC-V DIVW 的规定结果。
    int value, one = 1;
    asm volatile("divw %0, %1, %2" : "=r"(value) : "r"(one), "r"(zero));
    cprintf("value is %d.\n", value);
    assert(value == -1);
    return 0;
}
