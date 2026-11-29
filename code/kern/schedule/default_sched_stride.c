#include <defs.h>
#include <list.h>
#include <proc.h>
#include <assert.h>
#include <default_sched.h>
#include <stdio.h>

//lab6 function3 2412932：32 位模差比较需要活动 pass 的跨度严格小于 2^31。
static int proc_stride_comp_f(void *a, void *b) {
    struct proc_struct *pa = le2proc(a, lab6_run_pool), *pb = le2proc(b, lab6_run_pool);
    uint32_t delta = pa->lab6_stride - pb->lab6_stride;
    if (delta != 0) return delta & 0x80000000U ? -1 : 1;
    return pa->pid < pb->pid ? -1 : pa->pid != pb->pid;
}

static void stride_init(struct run_queue *rq) {
    list_init(&rq->run_list);
    rq->lab6_run_pool = NULL; rq->proc_num = 0; rq->stride_floor = 0;
    if (rq->max_time_slice <= 0) rq->max_time_slice = MAX_TIME_SLICE;
}

static void stride_enqueue(struct run_queue *rq, struct proc_struct *proc) {
    assert(proc->rq == NULL);
    /* A sleeper may have missed arbitrarily many wraps; a signed comparison
     * with its stale value is insufficient. Rejoin at the current baseline. */
    if (proc->sched_waking) {
        proc->lab6_stride = rq->stride_floor;
        proc->sched_waking = 0;
    }
    if (proc->time_slice <= 0 || proc->time_slice > rq->max_time_slice)
        proc->time_slice = rq->max_time_slice;
    rq->lab6_run_pool = skew_heap_insert(rq->lab6_run_pool, &proc->lab6_run_pool,
                                       proc_stride_comp_f);
    proc->rq = rq; rq->proc_num++;
}

static void stride_dequeue(struct run_queue *rq, struct proc_struct *proc) {
    assert(proc->rq == rq && rq->proc_num > 0);
    rq->lab6_run_pool = skew_heap_remove(rq->lab6_run_pool, &proc->lab6_run_pool,
                                       proc_stride_comp_f);
    skew_heap_init(&proc->lab6_run_pool);
    proc->rq = NULL; rq->proc_num--;
}

static struct proc_struct *stride_pick_next(struct run_queue *rq) {
    if (rq->lab6_run_pool == NULL) return NULL;
    struct proc_struct *proc = le2proc(rq->lab6_run_pool, lab6_run_pool);
    uint32_t weight = proc->lab6_priority ? proc->lab6_priority : 1;
    uint32_t step = BIG_STRIDE / weight;
    if (step == 0) step = 1;
    rq->stride_floor = proc->lab6_stride;
    /* Mutating an in-heap root before removing it breaks the heap order.
     * Repair it here; the generic framework still performs final dequeue. */
    rq->lab6_run_pool = skew_heap_remove(rq->lab6_run_pool, &proc->lab6_run_pool,
                                       proc_stride_comp_f);
    proc->lab6_stride += step;
    rq->lab6_run_pool = skew_heap_insert(rq->lab6_run_pool, &proc->lab6_run_pool,
                                       proc_stride_comp_f);
    return proc;
}

static void stride_proc_tick(struct run_queue *rq, struct proc_struct *proc) {
    if (proc->time_slice > 0) proc->time_slice--;
    if (proc->time_slice <= 0) proc->need_resched = 1;
}

struct sched_class stride_sched_class = {
    .name = "stride_scheduler", .init = stride_init,
    .enqueue = stride_enqueue, .dequeue = stride_dequeue,
    .pick_next = stride_pick_next, .proc_tick = stride_proc_tick,
};
