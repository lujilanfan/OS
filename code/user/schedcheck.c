#include <ulib.h>
#include <stdio.h>
#include <error.h>

static int raw_call(uintptr_t number, uintptr_t arg) {
    register uintptr_t a0 asm("a0") = number;
    register uintptr_t a1 asm("a1") = arg;
    asm volatile("ecall" : "+r"(a0) : "r"(a1) : "memory");
    return (int)a0;
}
int main(void) {
    int start = raw_call(17, 0);
    assert(start >= 0);
    assert(raw_call(255, 0) == 0);
    assert(raw_call(253, 0) == -E_INVAL);
    assert(raw_call(253, 30) == 0);
    int cpu = raw_call(254, 0);
    assert(cpu >= 0);
    volatile unsigned long work = 1;
    while (raw_call(254, 0) - cpu < 30) work = work * 1664525UL + 1013904223UL;
    assert(raw_call(17, 0) >= start + 28);
    for (int i = 0; i < 20; i++) yield();
    assert(raw_call(254, 0) >= cpu + 30);
    start = raw_call(17, 0); cpu = raw_call(254, 0);
    assert(raw_call(11, 30) == 0);
    assert(raw_call(17, 0) >= start + 30);
    assert(raw_call(254, 0) - cpu < 20);
    cprintf("schedcheck: time/priority/burst/cpu/yield PASS\n");
    return 0;
}
