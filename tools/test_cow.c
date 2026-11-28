/* Additional tests are injected into a temporary tree by verify_lab5.py. */
#include <assert.h>
#include <error.h>
#include <kmalloc.h>
#include <pmm.h>
#include <vmm.h>
#include <riscv.h>
#include <stdio.h>
#include <string.h>

extern unsigned int ksize(const void *block);

static struct mm_struct *test_mm(void)
{
    struct mm_struct *mm = mm_create();
    struct Page *root = alloc_page();
    assert(mm != NULL && root != NULL);
    mm->pgdir = page2kva(root);
    memset(mm->pgdir, 0, PGSIZE);
    return mm;
}

static void free_test_mm(struct mm_struct *mm)
{
    exit_mmap(mm);
    free_page(kva2page(mm->pgdir));
    mm_destroy(mm);
}

/* 仅编入 --extra 的临时副本。预算表示允许成功的 PMM 分配次数，
 * 不是页数；归零后本次测试的后续请求均返回 NULL。当前 alloc_pages
 * 只调用一次管理器，没有释放重试循环。free/nr_free 仍委托真实管理器。 */
static const struct pmm_manager *real_pmm;
static struct pmm_manager fault_pmm;
static int fault_budget;
static unsigned fault_successes, fault_denials;

static struct Page *fault_alloc_pages(size_t n)
{
    if (fault_budget == 0) {
        fault_denials++;
        return NULL;
    }
    struct Page *page = real_pmm->alloc_pages(n);
    if (page != NULL) {
        fault_budget--;
        fault_successes++;
    }
    return page;
}

static void fail_after(int successful_allocations)
{
    assert(successful_allocations >= 0 && pmm_manager != &fault_pmm);
    real_pmm = pmm_manager;
    fault_pmm = *real_pmm;
    fault_pmm.alloc_pages = fault_alloc_pages;
    fault_budget = successful_allocations;
    fault_successes = fault_denials = 0;
    pmm_manager = &fault_pmm;
}

static void stop_failing(void)
{
    assert(pmm_manager == &fault_pmm);
    pmm_manager = real_pmm;
}

static void test_page_table_failures(void)
{
    size_t free_before = nr_free_pages(), allocated = kallocated();
    for (int budget = 0; budget <= 1; budget++) {
        struct mm_struct *mm = test_mm();
        size_t free_with_root = nr_free_pages();
        fail_after(budget);
        pte_t *pte = get_pte(mm->pgdir, UTEXT, 1);
        stop_failing();
        assert(pte == NULL && fault_denials != 0);
        assert(fault_successes == (unsigned)budget);
        assert(mm->pgdir[PDX1(UTEXT)] == 0);
        assert(nr_free_pages() == free_with_root);
        free_test_mm(mm);
        assert(nr_free_pages() == free_before && kallocated() == allocated);
    }
    for (int budget = 0; budget <= 2; budget++) {
        struct mm_struct *mm = test_mm();
        size_t free_with_root = nr_free_pages();
        fail_after(budget);
        struct Page *page = pgdir_alloc_page(mm->pgdir, UTEXT, PTE_U | PTE_R | PTE_W);
        stop_failing();
        assert(page == NULL && fault_denials != 0);
        assert(fault_successes == (unsigned)budget);
        assert(mm->pgdir[PDX1(UTEXT)] == 0);
        assert(nr_free_pages() == free_with_root);
        free_test_mm(mm);
        assert(nr_free_pages() == free_before && kallocated() == allocated);
    }
    cprintf("[Extra OOM] PASS: get_pte budgets 0/1 and pgdir_alloc_page budgets 0/1/2 reclaim all pages\n");
}

static void test_cow_allocation_failure(void)
{
    size_t free_before = nr_free_pages(), allocated = kallocated();
    uintptr_t addr = UTEXT;
    struct mm_struct *parent = test_mm(), *child = test_mm();
    assert(mm_map(parent, addr, PGSIZE, VM_READ | VM_WRITE, NULL) == 0);
    struct Page *data = pgdir_alloc_page(parent->pgdir, addr, PTE_U | PTE_R | PTE_W);
    assert(data != NULL);
    memset(page2kva(data), 0x5a, PGSIZE);
    assert(dup_mmap(child, parent) == 0);
    pte_t *pp = get_pte(parent->pgdir, addr, 0), *cp = get_pte(child->pgdir, addr, 0);
    pte_t parent_pte = *pp, child_pte = *cp;
    assert(page_ref(data) == 2 && (parent_pte & PTE_COW) && (child_pte & PTE_COW));
    size_t free_shared = nr_free_pages(), copied = cow_copied_pages;
    fail_after(0);
    int ret = cow_resolve(child, addr);
    stop_failing();
    assert(ret == -E_NO_MEM && fault_denials != 0 && fault_successes == 0);
    assert(*pp == parent_pte && *cp == child_pte && page_ref(data) == 2);
    assert(nr_free_pages() == free_shared && cow_copied_pages == copied);
    for (size_t i = 0; i < PGSIZE; i++)
        assert(((unsigned char *)page2kva(data))[i] == 0x5a);
    assert(cow_resolve(child, addr) == 0);
    assert(pte2page(*cp) != data && pte2page(*pp) == data && page_ref(data) == 1);
    assert((*cp & PTE_W) && !(*cp & PTE_COW) && cow_copied_pages == copied + 1);
    char value = 'F', observed;
    assert(copy_to_user(child, (void *)addr, &value, 1));
    assert(copy_from_user(parent, &observed, (void *)addr, 1, 0) && observed == 0x5a);
    assert(copy_from_user(child, &observed, (void *)addr, 1, 0) && observed == 'F');
    free_test_mm(child);
    free_test_mm(parent);
    assert(nr_free_pages() == free_before && kallocated() == allocated);
    cprintf("[Extra OOM] PASS: failed COW preserves PTE/ref/content; retry isolates writes and reclaims\n");
}

static void test_partial_dup_failure(void)
{
    size_t free_before = nr_free_pages(), allocated = kallocated();
    uintptr_t first = UTEXT, second = UTEXT + PTSIZE;
    struct mm_struct *parent = test_mm();
    assert(mm_map(parent, first, PTSIZE + PGSIZE, VM_READ | VM_WRITE, NULL) == 0);
    struct Page *data1 = pgdir_alloc_page(parent->pgdir, first, PTE_U | PTE_R | PTE_W);
    struct Page *data2 = pgdir_alloc_page(parent->pgdir, second, PTE_U | PTE_R | PTE_W);
    assert(data1 != NULL && data2 != NULL);
    *(char *)page2kva(data1) = '1';
    *(char *)page2kva(data2) = '2';
    pte_t *pp1 = get_pte(parent->pgdir, first, 0), *pp2 = get_pte(parent->pgdir, second, 0);
    size_t free_parent = nr_free_pages(), allocated_parent = kallocated();
    bool saw_partial = 0, saw_success = 0;
    /* VMA 的 SLOB 分配可能复用已有页，故遍历预算并检查实际映射，
     * 不把某个固定预算误当成第几个 VMA/页表分配。 */
    for (int budget = 0; budget <= 8; budget++) {
        struct mm_struct *child = test_mm();
        fail_after(budget);
        int ret = dup_mmap(child, parent);
        stop_failing();
        if (ret == 0) {
            saw_success = 1;
        } else {
            assert(ret == -E_NO_MEM && fault_denials != 0);
            struct Page *mapped1 = get_page(child->pgdir, first, NULL);
            struct Page *mapped2 = get_page(child->pgdir, second, NULL);
            if (mapped1 != NULL && mapped2 == NULL) {
                saw_partial = 1;
                assert(mapped1 == data1 && page_ref(data1) == 2);
                assert(page_ref(data2) == 1 && (*pp1 & PTE_COW) && !(*pp1 & PTE_W));
            }
        }
        free_test_mm(child);
        assert(page_ref(data1) == 1 && page_ref(data2) == 1);
        assert(*(char *)page2kva(data1) == '1' && *(char *)page2kva(data2) == '2');
        assert(nr_free_pages() == free_parent && kallocated() == allocated_parent);
        /* 部分失败留下独占 COW 合法；下一次写原地恢复，不额外分配页。 */
        size_t reused = cow_reused_pages;
        if (*pp1 & PTE_COW) {
            assert(cow_resolve(parent, first) == 0);
            assert(pte2page(*pp1) == data1 && (*pp1 & PTE_W) && !(*pp1 & PTE_COW));
            reused++;
            assert(cow_reused_pages == reused);
        }
        if (*pp2 & PTE_COW) {
            assert(cow_resolve(parent, second) == 0);
            assert(pte2page(*pp2) == data2 && (*pp2 & PTE_W) && !(*pp2 & PTE_COW));
            reused++;
            assert(cow_reused_pages == reused);
        }
        assert(nr_free_pages() == free_parent);
        if (saw_partial && saw_success) break;
    }
    assert(saw_partial && saw_success);
    free_test_mm(parent);
    assert(nr_free_pages() == free_before && kallocated() == allocated);
    cprintf("[Extra OOM] PASS: partial dup_mmap failure reclaims child; exclusive parent COW reuses original pages\n");
}

static void test_allocator(void)
{
    size_t free_before = nr_free_pages(), allocated = kallocated();
    void *small = kmalloc(12);
    assert(small != NULL && kallocated() > allocated);
    kfree(small);
    assert(kallocated() == allocated);
    void *large = kmalloc(5000);
    assert(large != NULL && ksize(large) >= 5000);
    memset(large, 0x7a, 5000);
    kfree(large);
    void *objects[80];
    for (unsigned i = 0; i < 80; i++) {
        objects[i] = kmalloc(300);
        assert(objects[i] != NULL);
    }
    for (unsigned i = 0; i < 80; i++) kfree(objects[i]);
    assert(kallocated() == allocated && nr_free_pages() == free_before);
    cprintf("[Extra Allocator] PASS: non-power-of-two size, accounting, slab release\n");
}

/* 仅在临时测试内使用的故障注入：模拟内核别名写入绕开用户只读权限。 */
static void simulate_bad_copy(struct mm_struct *mm, uintptr_t addr, char value)
{
    struct Page *page = get_page(mm->pgdir, addr, NULL);
    assert(page != NULL);
    *((char *)page2kva(page) + PGOFF(addr)) = value;
}

void test_lab5_extra(void)
{
    test_allocator();
    test_page_table_failures();
    test_cow_allocation_failure();
    test_partial_dup_failure();
    size_t free_before = nr_free_pages(), allocated = kallocated();
    size_t shared = cow_shared_pages, copied = cow_copied_pages, reused = cow_reused_pages;
    uintptr_t rw = UTEXT, ro = UTEXT + PGSIZE;
    struct mm_struct *parent = test_mm(), *child = test_mm();
    assert(mm_map(parent, rw, PGSIZE, VM_READ | VM_WRITE, NULL) == 0);
    assert(mm_map(parent, ro, PGSIZE, VM_READ, NULL) == 0);
    struct Page *data = pgdir_alloc_page(parent->pgdir, rw, PTE_U | PTE_R | PTE_W);
    struct Page *text = pgdir_alloc_page(parent->pgdir, ro, PTE_U | PTE_R);
    assert(data != NULL && text != NULL);
    *(char *)page2kva(data) = 'A';
    *(char *)page2kva(text) = 'R';
    assert(dup_mmap(child, parent) == 0);
    pte_t *pp = get_pte(parent->pgdir, rw, 0), *cp = get_pte(child->pgdir, rw, 0);
    assert(pte2page(*pp) == pte2page(*cp) && page_ref(data) == 2);
    assert((*pp & PTE_COW) && (*cp & PTE_COW) && !(*pp & PTE_W) && !(*cp & PTE_W));
    assert(!(*get_pte(child->pgdir, ro, 0) & (PTE_COW | PTE_W)));
    assert(cow_shared_pages > shared);
    assert(do_pgfault(child, CAUSE_STORE_PAGE_FAULT, rw) == 0);
    assert(pte2page(*pp) != pte2page(*cp) && page_ref(data) == 1);
    assert(cow_copied_pages == copied + 1);
    char value = 'B', observed;
    assert(copy_to_user(child, (void *)rw, &value, 1));
    assert(copy_from_user(parent, &observed, (void *)rw, 1, 0) && observed == 'A');
    assert(do_pgfault(parent, CAUSE_STORE_PAGE_FAULT, rw) == 0);
    assert(pte2page(*pp) == data && (*pp & PTE_W) && !(*pp & PTE_COW));
    assert(cow_reused_pages == reused + 1);
    assert(do_pgfault(child, CAUSE_STORE_PAGE_FAULT, ro) != 0);
    cprintf("[Extra COW] PASS: shared/ref=2 -> copied -> exclusive/ref=1, readonly rejected\n");

    simulate_bad_copy(child, ro, 'X');
    assert(copy_from_user(parent, &observed, (void *)ro, 1, 0) && observed == 'X');
    cprintf("[Dirty COW model] vulnerable alias write changed parent readonly page: R -> X\n");
    *(char *)page2kva(text) = 'R';
    assert(!copy_to_user(child, (void *)ro, &value, 1));
    assert(copy_from_user(parent, &observed, (void *)ro, 1, 0) && observed == 'R');
    cprintf("[Dirty COW model] fixed copy_to_user rejected readonly mapping; parent remains R\n");

    // 全新 fork 后，单独验证内核 copyout 在共享 RW 页上先复制、再写入。
    struct mm_struct *other = test_mm();
    assert(dup_mmap(other, parent) == 0);
    value = 'K';
    assert(copy_to_user(other, (void *)rw, &value, 1));
    assert(copy_from_user(parent, &observed, (void *)rw, 1, 0) && observed == 'A');
    assert(copy_from_user(other, &observed, (void *)rw, 1, 0) && observed == 'K');
    assert(!user_mem_check(parent, (uintptr_t)-8, 32, 1));
    free_test_mm(other);
    free_test_mm(child);
    free_test_mm(parent);
    assert(nr_free_pages() == free_before && kallocated() == allocated);
    cprintf("[Extra COW] PASS: kernel copyout isolation, overflow check, full reclamation\n");
}
