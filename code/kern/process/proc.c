#include <proc.h>
#include <kmalloc.h>
#include <string.h>
#include <sync.h>
#include <pmm.h>
#include <error.h>
#include <sched.h>
#include <elf.h>
#include <vmm.h>
#include <trap.h>
#include <stdio.h>
#include <stdlib.h>
#include <assert.h>
#include <unistd.h>
#include <sbi.h>

/* ------------- process/thread mechanism design&implementation -------------
(an simplified Linux process/thread mechanism )
introduction:
  ucore implements a simple process/thread mechanism. process contains the independent memory sapce, at least one threads
for execution, the kernel data(for management), processor state (for context switch), files(in lab6), etc. ucore needs to
manage all these details efficiently. In ucore, a thread is just a special kind of process(share process's memory).
------------------------------
process state       :     meaning               -- reason
    PROC_UNINIT     :   uninitialized           -- alloc_proc
    PROC_SLEEPING   :   sleeping                -- try_free_pages, do_wait, do_sleep
    PROC_RUNNABLE   :   runnable(maybe running) -- proc_init, wakeup_proc,
    PROC_ZOMBIE     :   almost dead             -- do_exit

-----------------------------
process state changing:

  alloc_proc                                 RUNNING
      +                                   +--<----<--+
      +                                   + proc_run +
      V                                   +-->---->--+
PROC_UNINIT -- proc_init/wakeup_proc --> PROC_RUNNABLE -- try_free_pages/do_wait/do_sleep --> PROC_SLEEPING --
                                           A      +                                                           +
                                           |      +--- do_exit --> PROC_ZOMBIE                                +
                                           +                                                                  +
                                           -----------------------wakeup_proc----------------------------------
-----------------------------
process relations
parent:           proc->parent  (proc is children)
children:         proc->cptr    (proc is parent)
older sibling:    proc->optr    (proc is younger sibling)
younger sibling:  proc->yptr    (proc is older sibling)
-----------------------------
related syscall for process:
SYS_exit        : process exit,                           -->do_exit
SYS_fork        : create child process, dup mm            -->do_fork-->wakeup_proc
SYS_wait        : wait process                            -->do_wait
SYS_exec        : after fork, process execute a program   -->load a program and refresh the mm
SYS_clone       : create child thread                     -->do_fork-->wakeup_proc
SYS_yield       : process flag itself need resecheduling, -- proc->need_sched=1, then scheduler will rescheule this process
SYS_sleep       : process sleep                           -->do_sleep
SYS_kill        : kill process                            -->do_kill-->proc->flags |= PF_EXITING
                                                                 -->wakeup_proc-->do_wait-->do_exit
SYS_getpid      : get the process's pid

*/

// the process set's list
list_entry_t proc_list;

#define HASH_SHIFT 10
#define HASH_LIST_SIZE (1 << HASH_SHIFT)
#define pid_hashfn(x) (hash32(x, HASH_SHIFT))

// has list for process set based on pid
static list_entry_t hash_list[HASH_LIST_SIZE];

// idle proc
struct proc_struct *idleproc = NULL;
// init proc
struct proc_struct *initproc = NULL;
// current proc
struct proc_struct *current = NULL;

static int nr_process = 0;

void kernel_thread_entry(void);
void forkrets(struct trapframe *tf);
void switch_to(struct context *from, struct context *to);

void lab6_set_priority(uint32_t priority) {
    bool intr_flag; local_intr_save(intr_flag);
    sched_account_current();
    current->lab6_priority = priority ? priority : 1;
    current->sched_remainder = 0;
    current->need_resched = 1;
    cprintf("set priority to %u\n", current->lab6_priority);
    local_intr_restore(intr_flag);
}

//lab4 function2 2410718：PCB、内核栈与调度上下文的基础实现。
//lab5 function2 2412932 update alloc_proc
//lab6 function1-1 2410718 update alloc_proc
static struct proc_struct *
alloc_proc(void)
{
    struct proc_struct *proc = kmalloc(sizeof(*proc));
    if (proc != NULL)
    {
        memset(proc, 0, sizeof(*proc));
        proc->state = PROC_UNINIT;
        proc->pid = -1;
        proc->pgdir = boot_pgdir_pa;
        list_init(&proc->list_link);
        list_init(&proc->hash_link);
        proc->rq = NULL;
        list_init(&proc->run_link);
        list_init(&proc->timer_link);
        skew_heap_init(&proc->lab6_run_pool);
        proc->time_slice = 0;
        proc->lab6_stride = 0;
        proc->lab6_priority = 1;
        proc->sched_burst = proc->sched_remaining = ~(uint64_t)0;
        proc->sched_waking = 1;
        // exit_code、wait_state、父子/兄弟指针也必须在第一次 fork 前归零。
    }
    return proc;
}

//lab4 function3 2410764：切换内核上下文之前切换 Sv39 地址空间。
void
proc_run(struct proc_struct *proc)
{
    if (proc != current)
    {
        bool intr_flag;
        local_intr_save(intr_flag);
        struct proc_struct *prev = current;
        current = proc;
        write_csr(satp, ((uintptr_t)SATP_MODE_SV39 << 60) |
                            (proc->pgdir >> RISCV_PGSHIFT));
        flush_tlb();
        switch_to(&prev->context, &proc->context);
        local_intr_restore(intr_flag);
    }
}


// set_proc_name - set the name of proc
char *
set_proc_name(struct proc_struct *proc, const char *name)
{
    memset(proc->name, 0, sizeof(proc->name));
    return strncpy(proc->name, name, PROC_NAME_LEN);
}

// get_proc_name - get the name of proc
char *
get_proc_name(struct proc_struct *proc)
{
    static char name[PROC_NAME_LEN + 1];
    memset(name, 0, sizeof(name));
    return memcpy(name, proc->name, PROC_NAME_LEN);
}

// set_links - set the relation links of process
static void
set_links(struct proc_struct *proc)
{
    list_add(&proc_list, &(proc->list_link));
    proc->yptr = NULL;
    if ((proc->optr = proc->parent->cptr) != NULL)
    {
        proc->optr->yptr = proc;
    }
    proc->parent->cptr = proc;
    nr_process++;
}

// remove_links - clean the relation links of process
static void
remove_links(struct proc_struct *proc)
{
    list_del(&(proc->list_link));
    if (proc->optr != NULL)
    {
        proc->optr->yptr = proc->yptr;
    }
    if (proc->yptr != NULL)
    {
        proc->yptr->optr = proc->optr;
    }
    else
    {
        proc->parent->cptr = proc->optr;
    }
    nr_process--;
}

// get_pid - alloc a unique pid for process
static int
get_pid(void)
{
    static_assert(MAX_PID > MAX_PROCESS);
    struct proc_struct *proc;
    list_entry_t *list = &proc_list, *le;
    static int next_safe = MAX_PID, last_pid = MAX_PID;
    if (++last_pid >= MAX_PID)
    {
        last_pid = 1;
        goto inside;
    }
    if (last_pid >= next_safe)
    {
    inside:
        next_safe = MAX_PID;
    repeat:
        le = list;
        while ((le = list_next(le)) != list)
        {
            proc = le2proc(le, list_link);
            if (proc->pid == last_pid)
            {
                if (++last_pid >= next_safe)
                {
                    if (last_pid >= MAX_PID)
                    {
                        last_pid = 1;
                    }
                    next_safe = MAX_PID;
                    goto repeat;
                }
            }
            else if (proc->pid > last_pid && next_safe > proc->pid)
            {
                next_safe = proc->pid;
            }
        }
    }
    return last_pid;
}






// forkret -- the first kernel entry point of a new thread/process
// NOTE: the addr of forkret is setted in copy_thread function
//       after switch_to, the current proc will execute here.
static void
forkret(void)
{
    forkrets(current->tf);
}

// hash_proc - add proc into proc hash_list
static void
hash_proc(struct proc_struct *proc)
{
    list_add(hash_list + pid_hashfn(proc->pid), &(proc->hash_link));
}

// unhash_proc - delete proc from proc hash_list
static void
unhash_proc(struct proc_struct *proc)
{
    list_del(&(proc->hash_link));
}

// find_proc - find proc frome proc hash_list according to pid
struct proc_struct *
find_proc(int pid)
{
    if (0 < pid && pid < MAX_PID)
    {
        list_entry_t *list = hash_list + pid_hashfn(pid), *le = list;
        while ((le = list_next(le)) != list)
        {
            struct proc_struct *proc = le2proc(le, hash_link);
            if (proc->pid == pid)
            {
                return proc;
            }
        }
    }
    return NULL;
}

//lab5 function2 2412932 update kernel_thread
int
kernel_thread(int (*fn)(void *), void *arg, uint32_t clone_flags)
{
    struct trapframe tf;
    memset(&tf, 0, sizeof(tf));
    tf.gpr.s0 = (uintptr_t)fn;
    tf.gpr.s1 = (uintptr_t)arg;
    tf.status = (read_csr(sstatus) | SSTATUS_SPP | SSTATUS_SPIE) & ~SSTATUS_SIE;
    tf.epc = (uintptr_t)kernel_thread_entry;
    return do_fork(clone_flags | CLONE_VM, 0, &tf);
}


// setup_kstack - alloc pages with size KSTACKPAGE as process kernel stack
static int
setup_kstack(struct proc_struct *proc)
{
    struct Page *page = alloc_pages(KSTACKPAGE);
    if (page != NULL)
    {
        proc->kstack = (uintptr_t)page2kva(page);
        return 0;
    }
    return -E_NO_MEM;
}

// put_kstack - free the memory space of process kernel stack
static void
put_kstack(struct proc_struct *proc)
{
    free_pages(kva2page((void *)(proc->kstack)), KSTACKPAGE);
}

// setup_pgdir - alloc one page as PDT
static int
setup_pgdir(struct mm_struct *mm)
{
    struct Page *page;
    if ((page = alloc_page()) == NULL)
    {
        return -E_NO_MEM;
    }
    pde_t *pgdir = page2kva(page);
    memcpy(pgdir, boot_pgdir_va, PGSIZE);

    mm->pgdir = pgdir;
    return 0;
}

// put_pgdir - free the memory space of PDT
static void
put_pgdir(struct mm_struct *mm)
{
    free_page(kva2page(mm->pgdir));
}

//lab5 function3 2412932 update copy_mm
static int
copy_mm(uint32_t clone_flags, struct proc_struct *proc)
{
    struct mm_struct *oldmm = current->mm, *mm;
    int ret;
    if (oldmm == NULL)
    {
        return 0; // 内核线程使用 alloc_proc 预设的启动页表。
    }
    if (clone_flags & CLONE_VM)
    {
        mm = oldmm;
    }
    else
    {
        if ((mm = mm_create()) == NULL)
        {
            return -E_NO_MEM;
        }
        if ((ret = setup_pgdir(mm)) != 0)
        {
            mm_destroy(mm);
            return ret;
        }
        lock_mm(oldmm);
        ret = dup_mmap(mm, oldmm);
        unlock_mm(oldmm);
        if (ret != 0)
        {
            exit_mmap(mm);
            put_pgdir(mm);
            mm_destroy(mm);
            return ret;
        }
    }
    mm_count_inc(mm);
    proc->mm = mm;
    proc->pgdir = PADDR(mm->pgdir);
    return 0;
}

//lab4 function2 2410718；lab5 function3 2412932：父子共享同一返回点，子返回 0。
static void
copy_thread(struct proc_struct *proc, uintptr_t stack, struct trapframe *tf)
{
    proc->tf = (struct trapframe *)(proc->kstack + KSTACKSIZE - sizeof(*tf));
    *proc->tf = *tf;
    proc->tf->gpr.a0 = 0;
    proc->tf->gpr.sp = stack == 0 ? (uintptr_t)proc->tf : stack;
    proc->tf->status = (proc->tf->status | SSTATUS_SPIE) & ~SSTATUS_SIE;
    proc->context.ra = (uintptr_t)forkret;
    proc->context.sp = (uintptr_t)proc->tf;
}



//lab5 function2 2412932：ELF 段装载与第一次用户态返回现场。
static int
load_icode(unsigned char *binary, size_t size)
{
    struct elfhdr elf;
    struct mm_struct *mm = NULL;
    int ret = -E_INVAL_ELF;
    bool entry_ok = 0;
    if (size < sizeof(elf))
    {
        return ret;
    }
    memcpy(&elf, binary, sizeof(elf));
    if (elf.e_magic != ELF_MAGIC || elf.e_elf[0] != 2 || elf.e_elf[1] != 1 ||
        elf.e_machine != 243 || elf.e_type != 2 || elf.e_phentsize != sizeof(struct proghdr) ||
        elf.e_phoff > size || elf.e_phnum > (size - elf.e_phoff) / sizeof(struct proghdr))
    {
        return ret;
    }
    if ((mm = mm_create()) == NULL)
    {
        return -E_NO_MEM;
    }
    if ((ret = setup_pgdir(mm)) != 0)
    {
        goto bad_mm;
    }
    for (unsigned i = 0; i < elf.e_phnum; i++)
    {
        struct proghdr ph;
        memcpy(&ph, binary + elf.e_phoff + i * sizeof(ph), sizeof(ph));
        if (ph.p_type != ELF_PT_LOAD)
        {
            continue;
        }
        ret = -E_INVAL_ELF;
        // 空段也要先核对文件大小，避免 filesz > 0、memsz == 0 被直接忽略。
        if (ph.p_filesz > ph.p_memsz || ph.p_offset > size || ph.p_filesz > size - ph.p_offset)
        {
            goto bad_pgdir;
        }
        if (ph.p_memsz == 0)
        {
            continue;
        }
        if (ph.p_va < USERBASE || ph.p_va >= USERTOP || ph.p_memsz > USERTOP - ph.p_va ||
            ((ph.p_flags & ELF_PF_W) && !(ph.p_flags & ELF_PF_R)))
        {
            goto bad_pgdir;
        }
        uint32_t flags = 0, perm = PTE_U;
        if (ph.p_flags & ELF_PF_R) { flags |= VM_READ; perm |= PTE_R; }
        if (ph.p_flags & ELF_PF_W) { flags |= VM_WRITE; perm |= PTE_W; }
        if (ph.p_flags & ELF_PF_X) { flags |= VM_EXEC; perm |= PTE_X; }
        if (flags == 0 || (ret = mm_map(mm, ph.p_va, ph.p_memsz, flags, NULL)) != 0)
        {
            if (flags == 0) { ret = -E_INVAL_ELF; }
            goto bad_pgdir;
        }
        if ((flags & VM_EXEC) && elf.e_entry >= ph.p_va && elf.e_entry - ph.p_va < ph.p_memsz)
        {
            entry_ok = 1;
        }
        for (uintptr_t va = ROUNDDOWN(ph.p_va, PGSIZE); va < ph.p_va + ph.p_memsz; va += PGSIZE)
        {
            struct Page *page = pgdir_alloc_page(mm->pgdir, va, perm);
            if (page == NULL)
            {
                ret = -E_NO_MEM;
                goto bad_pgdir;
            }
            // 整页清零同时覆盖 BSS、段前对齐空隙与末页未使用字节。
            memset(page2kva(page), 0, PGSIZE);
            uintptr_t lo = va < ph.p_va ? ph.p_va : va;
            uintptr_t hi = va + PGSIZE;
            if (hi > ph.p_va + ph.p_filesz) { hi = ph.p_va + ph.p_filesz; }
            if (lo < hi)
            {
                memcpy((char *)page2kva(page) + lo - va,
                       binary + ph.p_offset + lo - ph.p_va, hi - lo);
            }
        }
    }
    ret = -E_INVAL_ELF;
    if (!entry_ok)
    {
        goto bad_pgdir;
    }
    if ((ret = mm_map(mm, USTACKTOP - USTACKSIZE, USTACKSIZE,
                      VM_READ | VM_WRITE | VM_STACK, NULL)) != 0)
    {
        goto bad_pgdir;
    }
    for (unsigned i = 1; i <= 4; i++)
    {
        struct Page *page = pgdir_alloc_page(mm->pgdir, USTACKTOP - i * PGSIZE,
                                            PTE_U | PTE_R | PTE_W);
        if (page == NULL)
        {
            ret = -E_NO_MEM;
            goto bad_pgdir;
        }
        memset(page2kva(page), 0, PGSIZE);
    }

    // 新镜像完整可用后才提交，装载失败时保留旧镜像和返回现场。
    bool intr_flag;
    local_intr_save(intr_flag);
    struct mm_struct *oldmm = current->mm;
    write_csr(satp, ((uintptr_t)SATP_MODE_SV39 << 60) | (boot_pgdir_pa >> RISCV_PGSHIFT));
    flush_tlb();
    if (oldmm != NULL && mm_count_dec(oldmm) == 0)
    {
        exit_mmap(oldmm);
        put_pgdir(oldmm);
        mm_destroy(oldmm);
    }
    mm_count_inc(mm);
    current->mm = mm;
    current->pgdir = PADDR(mm->pgdir);
    write_csr(satp, ((uintptr_t)SATP_MODE_SV39 << 60) | (current->pgdir >> RISCV_PGSHIFT));
    flush_tlb();
    uintptr_t status = read_csr(sstatus);
    memset(current->tf, 0, sizeof(*current->tf));
    current->tf->gpr.sp = USTACKTOP;
    current->tf->epc = elf.e_entry;
    current->tf->status = (status | SSTATUS_SPIE | SSTATUS_SUM) & ~(SSTATUS_SPP | SSTATUS_SIE);
    asm volatile("fence.i" ::: "memory");
    local_intr_restore(intr_flag);
    return 0;

bad_pgdir:
    exit_mmap(mm);
    put_pgdir(mm);
bad_mm:
    mm_destroy(mm);
    return ret;
}

int
do_execve(const char *name, size_t len, unsigned char *binary, size_t size)
{
    if (current->tf == NULL || len == 0 || size < sizeof(struct elfhdr) ||
        size > KMEMSIZE || !user_mem_check(current->mm, (uintptr_t)name, len, 0) ||
        !user_mem_check(current->mm, (uintptr_t)binary, size, 0))
    {
        return -E_INVAL;
    }
    char local_name[PROC_NAME_LEN + 1];
    size_t name_len = len < PROC_NAME_LEN ? len : PROC_NAME_LEN;
    memset(local_name, 0, sizeof(local_name));
    if (!copy_from_user(current->mm, local_name, name, name_len, 0))
    {
        return -E_INVAL;
    }
    // 使用精确页数暂存用户提供的镜像，避免 exec 提交时销毁自己的输入。
    // 该骨架的旧 kmalloc 大块分配按 order 舍入，不能假定它能容纳任意 size。
    size_t count = ROUNDUP(size, PGSIZE) / PGSIZE;
    struct Page *buffer = alloc_pages(count);
    if (buffer == NULL)
    {
        return -E_NO_MEM;
    }
    unsigned char *image = page2kva(buffer);
    if (!copy_from_user(current->mm, image, binary, size, 0))
    {
        free_pages(buffer, count);
        return -E_INVAL;
    }
    int ret = load_icode(image, size);
    free_pages(buffer, count);
    if (ret == 0)
    {
        set_proc_name(current, local_name);
    }
    return ret;
}

static int
kernel_execve(const char *name, unsigned char *binary, size_t size)
{
    // 不经 S 态 ecall（它属于 SBI）。先构造真实 Trap frame，再经统一汇编返回。
    // 成功路径由 forkrets -> __trapret -> sret 进入 U 态，不返回原 C 调用链。
    struct trapframe *tf = (struct trapframe *)(current->kstack + KSTACKSIZE - sizeof(*tf));
    struct trapframe *saved = current->tf;
    current->tf = tf;
    int ret = do_execve(name, strlen(name), binary, size);
    if (ret == 0)
    {
        forkrets(tf);
        panic("kernel_execve returned from user entry");
    }
    current->tf = saved;
    return ret;
}


//lab5 function3 2412932：资源全部就绪后再把进程登记到可调度集合。
int
do_fork(uint32_t clone_flags, uintptr_t stack, struct trapframe *tf)
{
    if (nr_process >= MAX_PROCESS)
    {
        return -E_NO_FREE_PROC;
    }
    struct proc_struct *proc = alloc_proc();
    if (proc == NULL)
    {
        return -E_NO_MEM;
    }
    proc->parent = current;
    int ret = setup_kstack(proc);
    if (ret != 0)
    {
        goto bad_proc;
    }
    if ((ret = copy_mm(clone_flags, proc)) != 0)
    {
        goto bad_stack;
    }
    copy_thread(proc, stack, tf);
    bool intr_flag;
    local_intr_save(intr_flag);
    proc->pid = get_pid();
    hash_proc(proc);
    set_links(proc);
    wakeup_proc(proc);
    local_intr_restore(intr_flag);
    return proc->pid;

bad_stack:
    put_kstack(proc);
bad_proc:
    kfree(proc);
    return ret;
}


//lab5 function4 2412932：exit 释放用户空间，wait 再释放 PCB 和正在使用过的内核栈。
int
do_exit(int error_code)
{
    if (current == idleproc || current == initproc)
    {
        panic("idle/init cannot exit");
    }
    bool intr_flag;
    local_intr_save(intr_flag);
    struct mm_struct *mm = current->mm;
    if (mm != NULL)
    {
        current->mm = NULL;
        current->pgdir = boot_pgdir_pa;
        write_csr(satp, ((uintptr_t)SATP_MODE_SV39 << 60) | (boot_pgdir_pa >> RISCV_PGSHIFT));
        flush_tlb();
        if (mm_count_dec(mm) == 0)
        {
            exit_mmap(mm);
            put_pgdir(mm);
            mm_destroy(mm);
        }
    }
    current->state = PROC_ZOMBIE;
    current->exit_code = error_code;
    current->wait_state = 0;
    if (current->parent->wait_state == WT_CHILD)
    {
        wakeup_proc(current->parent);
    }
    // 最老/最年轻兄弟的双向指针必须同时更新，保证 init 可以逐个收养并 wait。
    while (current->cptr != NULL)
    {
        struct proc_struct *child = current->cptr;
        current->cptr = child->optr;
        if (child->optr != NULL) { child->optr->yptr = NULL; }
        child->parent = initproc;
        child->yptr = NULL;
        child->optr = initproc->cptr;
        if (initproc->cptr != NULL) { initproc->cptr->yptr = child; }
        initproc->cptr = child;
        if (child->state == PROC_ZOMBIE && initproc->wait_state == WT_CHILD)
        {
            wakeup_proc(initproc);
        }
    }
    schedule();
    local_intr_restore(intr_flag);
    panic("do_exit resumed a zombie");
}

int
do_yield(void)
{
    current->need_resched = 1;
    return 0;
}

int
do_wait(int pid, int *code_store)
{
    if (pid < 0)
    {
        return -E_BAD_PROC;
    }
    if (code_store != NULL && !user_mem_check(current->mm, (uintptr_t)code_store, sizeof(int), 1))
    {
        return -E_INVAL;
    }
    for (;;)
    {
        bool intr_flag, has_child = 0;
        struct proc_struct *child = NULL;
        local_intr_save(intr_flag);
        if (pid > 0)
        {
            child = find_proc(pid);
            if (child != NULL && child->parent == current)
            {
                has_child = 1;
                if (child->state != PROC_ZOMBIE) { child = NULL; }
            }
            else { child = NULL; }
        }
        else
        {
            for (struct proc_struct *p = current->cptr; p != NULL; p = p->optr)
            {
                has_child = 1;
                if (p->state == PROC_ZOMBIE) { child = p; break; }
            }
        }
        if (child != NULL)
        {
            int code = child->exit_code;
            if (code_store != NULL && !copy_to_user(current->mm, code_store, &code, sizeof(code)))
            {
                local_intr_restore(intr_flag);
                return -E_INVAL;
            }
            unhash_proc(child);
            remove_links(child);
            put_kstack(child);
            kfree(child);
            local_intr_restore(intr_flag);
            return 0;
        }
        if (!has_child)
        {
            local_intr_restore(intr_flag);
            return -E_BAD_PROC;
        }
        // 查僵尸和进入睡眠是同一临界区，避免 child exit 与 parent wait 丢失唤醒。
        current->state = PROC_SLEEPING;
        current->wait_state = WT_CHILD;
        schedule();
        local_intr_restore(intr_flag);
        if (current->flags & PF_EXITING)
        {
            do_exit(-E_KILLED);
        }
    }
}

int
do_kill(int pid)
{
    bool intr_flag;
    local_intr_save(intr_flag);
    struct proc_struct *proc = find_proc(pid);
    int ret = -E_INVAL;
    if (proc != NULL && proc != idleproc && proc != initproc && proc->state != PROC_ZOMBIE &&
        !(proc->flags & PF_EXITING))
    {
        proc->flags |= PF_EXITING;
        if (proc->wait_state & WT_INTERRUPTED)
        {
            wakeup_proc(proc);
        }
        ret = 0;
    }
    local_intr_restore(intr_flag);
    return ret;
}


#define __KERNEL_EXECVE(name, binary, size) ({           \
    cprintf("kernel_execve: pid = %d, name = \"%s\".\n", \
            current->pid, name);                         \
    kernel_execve(name, binary, (size_t)(size));         \
})

#define KERNEL_EXECVE(x) ({                                    \
    extern unsigned char _binary_obj___user_##x##_out_start[], \
        _binary_obj___user_##x##_out_size[];                   \
    __KERNEL_EXECVE(#x, _binary_obj___user_##x##_out_start,    \
                    _binary_obj___user_##x##_out_size);        \
})

#define __KERNEL_EXECVE2(x, xstart, xsize) ({   \
    extern unsigned char xstart[], xsize[];     \
    __KERNEL_EXECVE(#x, xstart, (size_t)xsize); \
})

#define KERNEL_EXECVE2(x, xstart, xsize) __KERNEL_EXECVE2(x, xstart, xsize)


//lab5 function2 2412932：先用内核线程到达镜像入口，再通过 Trap 返回进入用户态。
static int
user_main(void *arg)
{
#ifdef TEST
    KERNEL_EXECVE2(TEST, TESTSTART, TESTSIZE);
#else
    KERNEL_EXECVE(priority);
#endif
    panic("user_main: exec failed");
}

static int
init_main(void *arg)
{
    size_t free_store = nr_free_pages();
    size_t allocated_store = kallocated();
    int pid = kernel_thread(user_main, NULL, 0);
    assert(pid > 0);
    while (do_wait(0, NULL) == 0)
    {
        // 除最初用户进程，还等待由退出父进程过继来的全部后代。
    }
    assert(nr_process == 2 && current->cptr == NULL);
    assert(list_next(&proc_list) == &initproc->list_link);
    assert(list_prev(&proc_list) == &initproc->list_link);
    cprintf("all user-mode processes have quit.\n");
    assert(kallocated() == allocated_store);
    cprintf("init free pages: before=%u after=%u\n", (unsigned)free_store, (unsigned)nr_free_pages());
    assert(nr_free_pages() == free_store);
    cprintf("init check memory pass.\n");
    sbi_shutdown();
    panic("SBI shutdown returned");
}

void
proc_init(void)
{
    list_init(&proc_list);
    for (unsigned i = 0; i < HASH_LIST_SIZE; i++)
    {
        list_init(hash_list + i);
    }
    idleproc = alloc_proc();
    assert(idleproc != NULL);
    idleproc->pid = 0;
    idleproc->state = PROC_RUNNABLE;
    idleproc->kstack = (uintptr_t)bootstack;
    idleproc->need_resched = 1;
    set_proc_name(idleproc, "idle");
    current = idleproc;
    nr_process = 1;
    int pid = kernel_thread(init_main, NULL, 0);
    assert(pid == 1);
    initproc = find_proc(pid);
    assert(initproc != NULL);
    set_proc_name(initproc, "init");
}

//lab4 function3 2410764
void
cpu_idle(void)
{
    for (;;)
    {
        if (current->need_resched)
        {
            schedule();
        }
    }
}
