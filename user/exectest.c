#include <ulib.h>
#include <stdio.h>
#include <string.h>
#include <elf.h>
#include <error.h>
#include <unistd.h>

/* 独立回归：从用户内存执行一个三指令 ELF，并验证 exec 失败不破坏旧镜像。 */
#define IMAGE_CODE_OFFSET 0x100
#define IMAGE_ENTRY 0x01000100
#define IMAGE_SIZE (IMAGE_CODE_OFFSET + 3 * sizeof(uint32_t))

static unsigned char image[IMAGE_SIZE] __attribute__((aligned(16)));
static volatile uint32_t old_image_marker = 0x13572468;
static int original_pid;

static intptr_t
raw_call(uintptr_t number, uintptr_t p1, uintptr_t p2, uintptr_t p3, uintptr_t p4)
{
    register uintptr_t a0 asm("a0") = number;
    register uintptr_t a1 asm("a1") = p1;
    register uintptr_t a2 asm("a2") = p2;
    register uintptr_t a3 asm("a3") = p3;
    register uintptr_t a4 asm("a4") = p4;
    register uintptr_t a5 asm("a5") = 0;
    asm volatile("ecall" : "+r"(a0) : "r"(a1), "r"(a2), "r"(a3),
                 "r"(a4), "r"(a5) : "memory");
    return (intptr_t)a0;
}

static void
make_image(void)
{
    struct elfhdr elf;
    struct proghdr ph;
    memset(&elf, 0, sizeof(elf));
    memset(&ph, 0, sizeof(ph));
    memset(image, 0, sizeof(image));
    elf.e_magic = ELF_MAGIC;
    elf.e_elf[0] = 2; // ELFCLASS64
    elf.e_elf[1] = 1; // ELFDATA2LSB
    elf.e_elf[2] = 1;
    elf.e_type = 2;
    elf.e_machine = 243; // EM_RISCV
    elf.e_version = 1;
    elf.e_entry = IMAGE_ENTRY;
    elf.e_phoff = sizeof(elf);
    elf.e_ehsize = sizeof(elf);
    elf.e_phentsize = sizeof(ph);
    elf.e_phnum = 1;
    ph.p_type = ELF_PT_LOAD;
    ph.p_flags = ELF_PF_R | ELF_PF_X;
    ph.p_offset = IMAGE_CODE_OFFSET;
    ph.p_va = IMAGE_ENTRY;
    ph.p_filesz = 3 * sizeof(uint32_t);
    ph.p_memsz = ph.p_filesz;
    ph.p_align = 4096;
    // 三条 RV64I 指令：addi a0,zero,1; addi a1,zero,42; ecall。
    // 本实验 ABI 中 a0 为 SYS_exit，a1 为退出状态，执行成功不会返回。
    const uint32_t code[] = {0x00100513, 0x02a00593, 0x00000073};
    memcpy(image, &elf, sizeof(elf));
    memcpy(image + sizeof(elf), &ph, sizeof(ph));
    memcpy(image + IMAGE_CODE_OFFSET, code, sizeof(code));
}

static intptr_t
exec_image(const void *binary, size_t size)
{
    static const char name[] = "exec-child";
    return raw_call(SYS_exec, (uintptr_t)name, sizeof(name) - 1,
                    (uintptr_t)binary, size);
}

static void
expect_failed_exec(intptr_t expected)
{
    uint32_t before = old_image_marker;
    assert(exec_image(image, sizeof(image)) == expected);
    assert(old_image_marker == before && getpid() == original_pid);
    old_image_marker = before + 1; // 原数据页仍可读写，旧执行流仍可发起系统调用。
}

int
main(void)
{
    original_pid = getpid();
    const uintptr_t invalid_calls[] = {0, 5, 32, 0xffffffffU, ~(uintptr_t)0};
    volatile struct {
        uint32_t low;
        int result;
        uint32_t high;
    } canary = {0xa55aa55aU, 0, 0x5aa55aa5U};
    for (unsigned i = 0; i < sizeof(invalid_calls) / sizeof(invalid_calls[0]); i++)
    {
        // 检查完整 RV64 返回字，而不先截断成 int，覆盖负错误码的符号扩展。
        assert(raw_call(invalid_calls[i], 0, 0, 0, 0) == -(intptr_t)E_INVAL);
        canary.result = getpid();
        assert(canary.result == original_pid);
        assert(canary.low == 0xa55aa55aU && canary.high == 0x5aa55aa5U);
    }
    cprintf("exectest: invalid syscall slots and RV64 return checks pass.\n");

    make_image();
    image[0] = 0; // 错误 ELF magic。
    expect_failed_exec(-E_INVAL_ELF);

    struct proghdr ph;
    make_image();
    memcpy(&ph, image + sizeof(struct elfhdr), sizeof(ph));
    ph.p_offset = sizeof(image) - 4; // 文件段尾部超出输入镜像。
    memcpy(image + sizeof(struct elfhdr), &ph, sizeof(ph));
    expect_failed_exec(-E_INVAL_ELF);

    make_image();
    memcpy(&ph, image + sizeof(struct elfhdr), sizeof(ph));
    ph.p_memsz = ph.p_filesz - 1;
    memcpy(image + sizeof(struct elfhdr), &ph, sizeof(ph));
    expect_failed_exec(-E_INVAL_ELF);

    make_image();
    memcpy(&ph, image + sizeof(struct elfhdr), sizeof(ph));
    ph.p_memsz = 0x80000000ULL; // 虚拟段跨越 USERTOP。
    memcpy(image + sizeof(struct elfhdr), &ph, sizeof(ph));
    expect_failed_exec(-E_INVAL_ELF);

    make_image();
    memcpy(&ph, image + sizeof(struct elfhdr), sizeof(ph));
    ph.p_flags = ELF_PF_R; // 入口不处于可执行段；该路径还需释放已分配的段页。
    memcpy(image + sizeof(struct elfhdr), &ph, sizeof(ph));
    expect_failed_exec(-E_INVAL_ELF);

    make_image();
    struct elfhdr elf;
    memcpy(&elf, image, sizeof(elf));
    elf.e_entry = IMAGE_ENTRY + 4096;
    memcpy(image, &elf, sizeof(elf));
    expect_failed_exec(-E_INVAL_ELF);

    uint32_t marker = old_image_marker;
    assert(exec_image((void *)1, sizeof(image)) == -E_INVAL);
    assert(raw_call(SYS_exec, 1, 4, (uintptr_t)image, sizeof(image)) == -E_INVAL);
    assert(exec_image((void *)0x7ffffffe, sizeof(image)) == -E_INVAL);
    assert(old_image_marker == marker && getpid() == original_pid);
    cprintf("exectest: rejected ELF and pointers preserve the original process.\n");

    // 一个正常可执行段不能掩盖另一个 filesz > memsz 的空内存段。
    make_image();
    memcpy(&elf, image, sizeof(elf));
    elf.e_phnum = 2;
    memcpy(image, &elf, sizeof(elf));
    memset(&ph, 0, sizeof(ph));
    ph.p_type = ELF_PT_LOAD;
    ph.p_flags = ELF_PF_R;
    ph.p_offset = IMAGE_CODE_OFFSET;
    ph.p_va = IMAGE_ENTRY + 2 * 4096;
    ph.p_filesz = 4;
    ph.p_memsz = 0;
    memcpy(image + sizeof(elf) + sizeof(ph), &ph, sizeof(ph));
    int malformed_pid = fork();
    assert(malformed_pid >= 0);
    if (malformed_pid == 0)
    {
        assert(exec_image(image, sizeof(image)) == -E_INVAL_ELF);
        exit(0);
    }
    int malformed_code = -1;
    assert(waitpid(malformed_pid, &malformed_code) == 0 && malformed_code == 0);
    cprintf("exectest: zero-sized segment with file data rejected.\n");

    make_image();
    // filesz 和 memsz 同为零的 PT_LOAD 合法，不能在修复中一概拒绝空段。
    memcpy(&elf, image, sizeof(elf));
    elf.e_phnum = 2;
    memcpy(image, &elf, sizeof(elf));
    ph.p_filesz = 0;
    memcpy(image + sizeof(elf) + sizeof(ph), &ph, sizeof(ph));
    int pid = fork();
    assert(pid >= 0);
    if (pid == 0)
    {
        exec_image(image, sizeof(image));
        panic("valid exec unexpectedly returned");
    }
    int code = -1;
    assert(waitpid(pid, &code) == 0 && code == 42);
    assert(old_image_marker == marker && getpid() == original_pid);
    cprintf("exectest: user-provided ELF exited with status 42.\n");
    cprintf("exectest pass.\n");
    return 0;
}
