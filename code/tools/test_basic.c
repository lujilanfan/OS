#include <defs.h>
#include <proc.h>
#include <sched.h>
#include <default_sched.h>
#include <clock.h>
#include <assert.h>
#include <string.h>
#include <stdio.h>
extern uint64_t host_now;
extern struct sched_class fifo_sched_class, sjf_sched_class, srtf_sched_class;
extern struct sched_class priority_sched_class, mlfq_sched_class, cfs_sched_class;
static struct proc_struct p[3], idle;
static void prepare(struct sched_class *c, struct run_queue *rq) {
    memset(rq, 0, sizeof(*rq)); memset(p, 0, sizeof(p));
    current = NULL; idleproc = &idle; host_now = 0; c->init(rq);
    for (int i = 0; i < 3; i++) {
        p[i].pid = i + 10; p[i].state = PROC_RUNNABLE; p[i].lab6_priority = i + 1;
        p[i].sched_burst = p[i].sched_remaining = (3 - i) * (CLOCK_FREQ / 100);
        list_init(&p[i].run_link);
    }
}
static void pick_order(struct sched_class *c, int first) {
    struct run_queue rq; prepare(c, &rq);
    for (int i = 0; i < 3; i++) c->enqueue(&rq, &p[i]);
    assert(c->pick_next(&rq) == &p[first]);
    for (int i = 0; i < 3; i++) c->dequeue(&rq, &p[i]);
    assert(c->pick_next(&rq) == NULL && rq.proc_num == 0);
}
static void preemption(void) {
    struct run_queue rq; prepare(&srtf_sched_class, &rq); current = &p[0];
    srtf_sched_class.enqueue(&rq, &p[2]);
    srtf_sched_class.check_preempt(&rq, &p[2]); assert(current->need_resched);
    current->need_resched = 0; fifo_sched_class.proc_tick(&rq, current);
    assert(!current->need_resched); sjf_sched_class.proc_tick(&rq, current);
    assert(!current->need_resched);
    current->time_slice = 1; priority_sched_class.proc_tick(&rq, current);
    assert(current->need_resched);
    cprintf("FIFO/SJF/SRTF/priority: selection and preemption PASS\n");
}
static void mlfq(void) {
    struct run_queue rq; prepare(&mlfq_sched_class, &rq);
    mlfq_sched_class.enqueue(&rq, &p[0]);
    current = mlfq_sched_class.pick_next(&rq); mlfq_sched_class.dequeue(&rq, current);
    assert(current->sched_level == 0 && current->time_slice == 1);
    mlfq_sched_class.proc_tick(&rq, current);
    assert(current->need_resched && current->sched_level == 1);
    mlfq_sched_class.enqueue(&rq, current);
    current = mlfq_sched_class.pick_next(&rq); mlfq_sched_class.dequeue(&rq, current);
    assert(current->time_slice == 2);
    mlfq_sched_class.proc_tick(&rq, current); assert(current->time_slice == 1);
    mlfq_sched_class.enqueue(&rq, current); mlfq_sched_class.dequeue(&rq, current);
    assert(current->time_slice == 1); /* yield cannot mint a fresh allotment */
    p[1].sched_level = 2; mlfq_sched_class.enqueue(&rq, &p[1]);
    host_now = CLOCK_FREQ;
    mlfq_sched_class.proc_tick(&rq, current);
    assert(p[1].sched_level == 0 && current->sched_level == 0);
    cprintf("MLFQ: demotion/preserved allotment/periodic boost PASS\n");
}
static void cfs(void) {
    struct run_queue rq; struct sched_class *c = &cfs_sched_class; prepare(c, &rq);
    uint64_t service[3] = {0};
    for (int i = 0; i < 3; i++) c->enqueue(&rq, &p[i]);
    for (int n = 0; n < 6000; n++) {
        current = c->pick_next(&rq); c->dequeue(&rq, current);
        uint64_t delta = CLOCK_FREQ / 100;
        current->sched_runtime += delta; service[current - p] += delta;
        host_now += delta; c->account(&rq, current, delta);
        c->proc_tick(&rq, current); c->enqueue(&rq, current);
    }
    for (int i = 0; i < 3; i++) {
        uint64_t expected = (uint64_t)(i + 1) * 1000 * (CLOCK_FREQ / 100);
        uint64_t error = service[i] > expected ? service[i] - expected : expected - service[i];
        assert(error <= CLOCK_FREQ / 50);
    }
    for (int i = 0; i < 3; i++) c->dequeue(&rq, &p[i]);
    prepare(c, &rq); current = &p[0];
    for (int i = 0; i < 1000; i++) c->account(&rq, current, 1);
    assert(current->sched_vruntime == 1024000);
    current->lab6_priority = 3; current->sched_vruntime = 0;
    for (int i = 0; i < 3; i++) c->account(&rq, current, 1);
    assert(current->sched_vruntime == 1024 && current->sched_remainder == 0);
    rq.cfs_min_vruntime = 1000000; p[1].sched_waking = 1;
    c->enqueue(&rq, &p[1]);
    assert(p[1].sched_vruntime >= rq.cfs_min_vruntime);
    cprintf("CFS: weighted actual service/subtick accounting/remainder/wakeup PASS\n");
}
int main(void) {
    pick_order(&fifo_sched_class, 0); pick_order(&sjf_sched_class, 2);
    pick_order(&srtf_sched_class, 2); pick_order(&priority_sched_class, 2);
    preemption(); mlfq(); cfs();
    cprintf("Challenge policy host tests PASS\n"); return 0;
}
