#include <defs.h>
#include <proc.h>
#include <sched.h>
#include <default_sched.h>
#include <assert.h>
#include <string.h>
#include <stdio.h>

void test_lab6_rr_scheduler(void);
void test_lab6_stride_scheduler(void);
static struct proc_struct p[5];
static void reset(void) {
    memset(p, 0, sizeof(p));
    for (int i = 0; i < 5; i++) {
        p[i].pid = i + 10; p[i].state = PROC_RUNNABLE;
        p[i].lab6_priority = i + 1;
        list_init(&p[i].run_link); skew_heap_init(&p[i].lab6_run_pool);
    }
}
static void rr_boundaries(void) {
    struct run_queue rq; memset(&rq, 0, sizeof(rq)); reset();
    default_sched_class.init(&rq);
    assert(default_sched_class.pick_next(&rq) == NULL);
    p[0].time_slice = -2; p[1].time_slice = 2; p[2].time_slice = 999;
    for (int i = 0; i < 3; i++) default_sched_class.enqueue(&rq, &p[i]);
    assert(p[0].time_slice == MAX_TIME_SLICE && p[1].time_slice == 2);
    assert(p[2].time_slice == MAX_TIME_SLICE && rq.proc_num == 3);
    default_sched_class.dequeue(&rq, &p[1]);
    assert(p[1].rq == NULL && list_empty(&p[1].run_link));
    assert(default_sched_class.pick_next(&rq) == &p[0]);
    default_sched_class.dequeue(&rq, &p[0]);
    assert(default_sched_class.pick_next(&rq) == &p[2]);
    default_sched_class.dequeue(&rq, &p[2]);
    assert(rq.proc_num == 0 && default_sched_class.pick_next(&rq) == NULL);
    p[0].time_slice = 0; default_sched_class.proc_tick(&rq, &p[0]);
    assert(p[0].need_resched && p[0].time_slice == 0);
    cprintf("RR: empty/order/arbitrary removal/ownership/slice boundaries PASS\n");
}
static void stride_fairness(void) {
    struct run_queue rq; memset(&rq, 0, sizeof(rq)); reset();
    stride_sched_class.init(&rq); int counts[5] = {0};
    for (int i = 0; i < 5; i++) stride_sched_class.enqueue(&rq, &p[i]);
    for (int n = 0; n < 15000; n++) {
        struct proc_struct *next = stride_sched_class.pick_next(&rq);
        assert(next >= p && next < p + 5); counts[next - p]++;
        stride_sched_class.dequeue(&rq, next);
        assert(next->rq == NULL);
        stride_sched_class.enqueue(&rq, next);
    }
    for (int i = 0; i < 5; i++) {
        assert(counts[i] >= (i + 1) * 1000 - 2 && counts[i] <= (i + 1) * 1000 + 2);
        cprintf("stride weight=%d dispatches=%d\n", i + 1, counts[i]);
    }
    for (int i = 4; i >= 0; i--) stride_sched_class.dequeue(&rq, &p[i]);
    assert(rq.proc_num == 0 && rq.lab6_run_pool == NULL);
    cprintf("Stride: weighted allocations across repeated uint32 wrap PASS\n");
}
static void stride_wrap(void) {
    struct run_queue rq; memset(&rq, 0, sizeof(rq)); reset();
    stride_sched_class.init(&rq);
    p[0].lab6_stride = 0xfffffff0U; p[1].lab6_stride = 0x10U;
    stride_sched_class.enqueue(&rq, &p[0]); stride_sched_class.enqueue(&rq, &p[1]);
    assert(stride_sched_class.pick_next(&rq) == &p[0]);
    stride_sched_class.dequeue(&rq, &p[0]);
    assert(stride_sched_class.pick_next(&rq) == &p[1]);
    stride_sched_class.dequeue(&rq, &p[1]);
    p[0].lab6_priority = 0; p[0].lab6_stride = 1;
    stride_sched_class.enqueue(&rq, &p[0]);
    assert(stride_sched_class.pick_next(&rq) == &p[0] && p[0].lab6_stride != 1);
    stride_sched_class.dequeue(&rq, &p[0]);
    p[0].lab6_priority = 0xffffffffU; p[0].lab6_stride = 0;
    stride_sched_class.enqueue(&rq, &p[0]); stride_sched_class.pick_next(&rq);
    assert(p[0].lab6_stride != 0); stride_sched_class.dequeue(&rq, &p[0]);
    cprintf("Stride: wrap/zero priority/nonzero step PASS\n");
}
int main(void) {
    test_lab6_rr_scheduler(); test_lab6_stride_scheduler();
    rr_boundaries(); stride_wrap(); stride_fairness();
    cprintf("RR/Stride host tests PASS\n"); return 0;
}
