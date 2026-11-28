#include <stdio.h>
#include <ulib.h>

/* RISC-V 用户态不能写 supervisor CSR；用真实非法特权访问替代 x86 TSS 示例。 */

int
main(void) {
    asm volatile("csrw sscratch, zero" ::: "memory");
    panic("FAIL: T.T\n");
}
