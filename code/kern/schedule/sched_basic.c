/* Challenge 1, 2410718: explicit burst hints make SJF/SRTF inputs reproducible. */
#include <proc.h>
#include <sched.h>
#include <default_sched.h>
#include <clock.h>
#include <assert.h>

static void basic_init(struct run_queue *rq) {
    list_init(&rq->run_list); rq->proc_num = 0; rq->lab6_run_pool = NULL;
    if (rq->max_time_slice <= 0) rq->max_time_slice = MAX_TIME_SLICE;
    rq->epoch = sched_clock() / (CLOCK_FREQ / 2);
}
static void basic_enqueue(struct run_queue *rq, struct proc_struct *p) {
    assert(p->rq == NULL && list_empty(&p->run_link));
    if (p->time_slice <= 0 || p->time_slice > rq->max_time_slice)
        p->time_slice = rq->max_time_slice;
    list_add_before(&rq->run_list, &p->run_link); p->rq = rq; rq->proc_num++;
}
static void basic_dequeue(struct run_queue *rq, struct proc_struct *p) {
    assert(p->rq == rq && rq->proc_num);
    list_del_init(&p->run_link); p->rq = NULL; rq->proc_num--;
}
static struct proc_struct *fifo_pick(struct run_queue *rq) {
    return list_empty(&rq->run_list) ? NULL : le2proc(list_next(&rq->run_list), run_link);
}
static void nonpreempt_tick(struct run_queue *rq, struct proc_struct *p) { }
static void rr_tick(struct run_queue *rq, struct proc_struct *p) {
    if (p->time_slice > 0) p->time_slice--;
    if (p->time_slice <= 0) p->need_resched = 1;
}
static struct proc_struct *shortest(struct run_queue *rq, bool remaining) {
    struct proc_struct *best = NULL;
    for (list_entry_t *le = list_next(&rq->run_list); le != &rq->run_list; le = list_next(le)) {
        struct proc_struct *p = le2proc(le, run_link);
        uint64_t key = remaining ? p->sched_remaining : p->sched_burst;
        uint64_t old = best ? (remaining ? best->sched_remaining : best->sched_burst) : 0;
        if (!best || key < old) best = p;
    }
    return best;
}
static struct proc_struct *sjf_pick(struct run_queue *rq) { return shortest(rq, 0); }
static struct proc_struct *srtf_pick(struct run_queue *rq) { return shortest(rq, 1); }
static void srtf_tick(struct run_queue *rq, struct proc_struct *p) { p->need_resched = 1; }
static void srtf_preempt(struct run_queue *rq, struct proc_struct *p) {
    if (current && p->sched_remaining < current->sched_remaining) current->need_resched = 1;
}
static struct proc_struct *priority_pick(struct run_queue *rq) {
    struct proc_struct *best = NULL;
    for (list_entry_t *le = list_next(&rq->run_list); le != &rq->run_list; le = list_next(le)) {
        struct proc_struct *p = le2proc(le, run_link);
        if (!best || p->lab6_priority > best->lab6_priority) best = p;
    }
    return best;
}
static void priority_preempt(struct run_queue *rq, struct proc_struct *p) {
    if (current && p->lab6_priority > current->lab6_priority) current->need_resched = 1;
}

#define MLFQ_LEVELS 3
#define MLFQ_BOOST (CLOCK_FREQ / 2)
static int allotment(unsigned int level) { return 1 << level; }
static void boost(struct run_queue *rq, struct proc_struct *p) {
    uint64_t epoch = sched_clock() / MLFQ_BOOST;
    if (epoch == rq->epoch) return;
    rq->epoch = epoch;
    for (list_entry_t *le = list_next(&rq->run_list); le != &rq->run_list; le = list_next(le)) {
        struct proc_struct *q = le2proc(le, run_link);
        q->sched_level = 0; q->time_slice = 1; q->sched_epoch = epoch;
    }
    if (p) { p->sched_level = 0; p->time_slice = 1; p->sched_epoch = epoch; p->need_resched = 1; }
}
static void mlfq_enqueue(struct run_queue *rq, struct proc_struct *p) {
    assert(p->rq == NULL && list_empty(&p->run_link));
    if (p->sched_waking || p->sched_epoch != rq->epoch) {
        p->sched_level = 0; p->time_slice = 1; p->sched_epoch = rq->epoch;
        p->sched_waking = 0;
    }
    assert(p->sched_level < MLFQ_LEVELS);
    if (p->time_slice <= 0 || p->time_slice > allotment(p->sched_level))
        p->time_slice = allotment(p->sched_level);
    list_add_before(&rq->run_list, &p->run_link); p->rq = rq; rq->proc_num++;
}
static struct proc_struct *mlfq_pick(struct run_queue *rq) {
    boost(rq, NULL); struct proc_struct *best = NULL;
    for (list_entry_t *le = list_next(&rq->run_list); le != &rq->run_list; le = list_next(le)) {
        struct proc_struct *p = le2proc(le, run_link);
        if (!best || p->sched_level < best->sched_level) best = p;
    }
    return best;
}
static void mlfq_tick(struct run_queue *rq, struct proc_struct *p) {
    uint64_t old = rq->epoch; boost(rq, p); if (old != rq->epoch) return;
    if (p->time_slice > 0) p->time_slice--;
    if (p->time_slice <= 0) {
        if (p->sched_level + 1 < MLFQ_LEVELS) p->sched_level++;
        p->need_resched = 1;
    }
}
static void mlfq_preempt(struct run_queue *rq, struct proc_struct *p) {
    if (current && p->sched_level < current->sched_level) current->need_resched = 1;
}

#define BASIC_CLASS(symbol, text, pick, tick, preempt) \
struct sched_class symbol = { .name = text, .init = basic_init, \
    .enqueue = basic_enqueue, .dequeue = basic_dequeue, .pick_next = pick, \
    .proc_tick = tick, .check_preempt = preempt }
BASIC_CLASS(fifo_sched_class, "FIFO_scheduler", fifo_pick, nonpreempt_tick, NULL);
BASIC_CLASS(sjf_sched_class, "SJF_scheduler", sjf_pick, nonpreempt_tick, NULL);
BASIC_CLASS(srtf_sched_class, "SRTF_scheduler", srtf_pick, srtf_tick, srtf_preempt);
BASIC_CLASS(priority_sched_class, "priority_scheduler", priority_pick, rr_tick, priority_preempt);
struct sched_class mlfq_sched_class = {
    .name = "MLFQ_scheduler", .init = basic_init, .enqueue = mlfq_enqueue,
    .dequeue = basic_dequeue, .pick_next = mlfq_pick, .proc_tick = mlfq_tick,
    .check_preempt = mlfq_preempt,
};
