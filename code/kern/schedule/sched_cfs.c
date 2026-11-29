/* Challenge 2, 2412932: classic CFS mechanism, adapted to a single-hart ucore.
 * Reference: Linux v6.5 kernel/sched/fair.c and sched-design-CFS documentation.
 * This implementation uses the teaching kernel's positive priority as weight. */
#include <proc.h>
#include <sched.h>
#include <default_sched.h>
#include <clock.h>
#include <assert.h>

#define NICE_0_LOAD 1024ULL
#define MIN_GRANULARITY (CLOCK_FREQ / TIMER_HZ)
#define TARGET_LATENCY (12 * MIN_GRANULARITY)
static uint64_t weight(struct proc_struct *p) { return p->lab6_priority ? p->lab6_priority : 1; }
static struct proc_struct *entity(struct rb_node *n) { return n ? le2proc(n, sched_node) : NULL; }
static void update_min(struct run_queue *rq, struct proc_struct *p) {
    struct proc_struct *left = entity(rq->cfs_leftmost);
    uint64_t candidate = p ? p->sched_vruntime : rq->cfs_min_vruntime;
    if (left && (!p || left->sched_vruntime < candidate)) candidate = left->sched_vruntime;
    if (candidate > rq->cfs_min_vruntime) rq->cfs_min_vruntime = candidate;
}
static void cfs_init(struct run_queue *rq) {
    list_init(&rq->run_list); rq->proc_num = 0; rq->lab6_run_pool = NULL;
    rq->cfs_tree.node = rq->cfs_leftmost = NULL;
    rq->cfs_weight = rq->cfs_min_vruntime = 0;
    if (rq->max_time_slice <= 0) rq->max_time_slice = MAX_TIME_SLICE;
}
static void cfs_enqueue(struct run_queue *rq, struct proc_struct *p) {
    assert(p->rq == NULL);
    if (p->sched_waking && p->sched_vruntime < rq->cfs_min_vruntime) {
        p->sched_vruntime = rq->cfs_min_vruntime; p->sched_remainder = 0;
    }
    p->sched_waking = 0;
    struct rb_node **link = &rq->cfs_tree.node, *parent = NULL;
    while (*link) {
        parent = *link; struct proc_struct *other = entity(parent);
        bool before = p->sched_vruntime < other->sched_vruntime ||
            (p->sched_vruntime == other->sched_vruntime && p->pid < other->pid);
        link = before ? &parent->left : &parent->right;
    }
    rb_link_node(&p->sched_node, parent, link); rb_insert_color(&p->sched_node, &rq->cfs_tree);
    rq->cfs_leftmost = rb_first(&rq->cfs_tree);
    rq->cfs_weight += weight(p); rq->proc_num++; p->rq = rq;
}
static void cfs_dequeue(struct run_queue *rq, struct proc_struct *p) {
    assert(p->rq == rq && rq->proc_num > 0 && rq->cfs_weight >= weight(p));
    rb_erase(&p->sched_node, &rq->cfs_tree); rq->cfs_leftmost = rb_first(&rq->cfs_tree);
    rq->cfs_weight -= weight(p); rq->proc_num--; p->rq = NULL;
}
static struct proc_struct *cfs_pick(struct run_queue *rq) {
    struct proc_struct *p = entity(rq->cfs_leftmost);
    if (!p) return NULL;
    uint64_t period = (uint64_t)rq->proc_num * MIN_GRANULARITY;
    if (period < TARGET_LATENCY) period = TARGET_LATENCY;
    uint64_t budget = period * weight(p) / rq->cfs_weight;
    p->sched_budget = budget < MIN_GRANULARITY ? MIN_GRANULARITY : budget;
    p->sched_slice_start = p->sched_runtime;
    return p;
}
static void cfs_account(struct run_queue *rq, struct proc_struct *p, uint64_t delta) {
    uint64_t numerator = delta * NICE_0_LOAD + p->sched_remainder, w = weight(p);
    p->sched_vruntime += numerator / w; p->sched_remainder = numerator % w;
    update_min(rq, p);
}
static void cfs_tick(struct run_queue *rq, struct proc_struct *p) {
    uint64_t elapsed = p->sched_runtime - p->sched_slice_start;
    struct proc_struct *left = entity(rq->cfs_leftmost);
    if (elapsed >= p->sched_budget ||
        (elapsed >= MIN_GRANULARITY && left && p->sched_vruntime > left->sched_vruntime &&
         p->sched_vruntime - left->sched_vruntime > MIN_GRANULARITY * NICE_0_LOAD / weight(p)))
        p->need_resched = 1;
}
static void cfs_preempt(struct run_queue *rq, struct proc_struct *p) {
    if (current && current->sched_vruntime > p->sched_vruntime &&
        current->sched_vruntime - p->sched_vruntime > MIN_GRANULARITY * NICE_0_LOAD / weight(current))
        current->need_resched = 1;
}
struct sched_class cfs_sched_class = {
    .name = "CFS_scheduler", .init = cfs_init, .enqueue = cfs_enqueue, .dequeue = cfs_dequeue,
    .pick_next = cfs_pick, .proc_tick = cfs_tick, .account = cfs_account,
    .check_preempt = cfs_preempt,
};
