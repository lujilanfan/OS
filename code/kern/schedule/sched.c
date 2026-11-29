#include <list.h>
#include <sync.h>
#include <proc.h>
#include <sched.h>
#include <stdio.h>
#include <assert.h>
#include <default_sched.h>
#include <clock.h>
#include <error.h>

// the list of timer
static list_entry_t timer_list;

static struct sched_class *sched_class;

static struct run_queue *rq;

uint64_t sched_clock(void) { return clock_read(); }

/* Called with interrupts disabled. The current process is not in the queue. */
static void account_current(void) {
    if (current == NULL || current == idleproc) return;
    uint64_t now = sched_clock(), delta = now - current->sched_stamp;
    current->sched_stamp = now;
    current->sched_runtime += delta;
    if (current->sched_remaining != ~(uint64_t)0)
        current->sched_remaining = delta < current->sched_remaining ?
                                   current->sched_remaining - delta : 0;
    if (sched_class->account != NULL) sched_class->account(rq, current, delta);
}

void sched_account_current(void) {
    bool intr_flag; local_intr_save(intr_flag);
    account_current();
    local_intr_restore(intr_flag);
}

uint64_t sched_cpu_time(void) {
    bool intr_flag; local_intr_save(intr_flag);
    account_current();
    uint64_t result = current->sched_runtime;
    local_intr_restore(intr_flag);
    return result;
}

int sched_set_burst(uint32_t msec) {
    if (msec == 0 || msec > 60000) return -E_INVAL;
    bool intr_flag; local_intr_save(intr_flag);
    account_current();
    current->sched_burst = current->sched_remaining = (uint64_t)msec * (CLOCK_FREQ / 1000);
    current->need_resched = 1;
    local_intr_restore(intr_flag);
    return 0;
}

int sched_sleep(uint32_t msec) {
    if (msec > 60000) return -E_INVAL;
    if (msec == 0) return do_yield();
    bool intr_flag; local_intr_save(intr_flag);
    assert(current != idleproc && current->rq == NULL && list_empty(&current->timer_link));
    current->wake_deadline = sched_clock() + (uint64_t)msec * (CLOCK_FREQ / 1000);
    current->state = PROC_SLEEPING; current->wait_state = WT_TIMER;
    list_entry_t *at = list_next(&timer_list);
    while (at != &timer_list &&
           le2proc(at, timer_link)->wake_deadline <= current->wake_deadline) at = list_next(at);
    list_add_before(at, &current->timer_link);
    schedule();
    local_intr_restore(intr_flag);
    return 0;
}

static inline void
sched_class_enqueue(struct proc_struct *proc)
{
    if (proc != idleproc)
    {
        sched_class->enqueue(rq, proc);
    }
}

static inline void
sched_class_dequeue(struct proc_struct *proc)
{
    sched_class->dequeue(rq, proc);
}

static inline struct proc_struct *
sched_class_pick_next(void)
{
    return sched_class->pick_next(rq);
}

void sched_class_proc_tick(struct proc_struct *proc)
{
    account_current();
    while (!list_empty(&timer_list)) {
        struct proc_struct *sleeper = le2proc(list_next(&timer_list), timer_link);
        if (sleeper->wake_deadline > sched_clock()) break;
        wakeup_proc(sleeper);
    }
    if (proc != idleproc)
    {
        sched_class->proc_tick(rq, proc);
    }
    else
    {
        proc->need_resched = 1;
    }
}

static struct run_queue __rq;

void sched_init(void)
{
    list_init(&timer_list);

#if SCHED_POLICY == SCHED_RR
    sched_class = &default_sched_class;
#elif SCHED_POLICY == SCHED_STRIDE
    sched_class = &stride_sched_class;
#elif SCHED_POLICY == SCHED_FIFO
    sched_class = &fifo_sched_class;
#elif SCHED_POLICY == SCHED_SJF
    sched_class = &sjf_sched_class;
#elif SCHED_POLICY == SCHED_SRTF
    sched_class = &srtf_sched_class;
#elif SCHED_POLICY == SCHED_PRIORITY
    sched_class = &priority_sched_class;
#elif SCHED_POLICY == SCHED_MLFQ
    sched_class = &mlfq_sched_class;
#elif SCHED_POLICY == SCHED_CFS
    sched_class = &cfs_sched_class;
#else
#error Invalid SCHED_POLICY
#endif

    rq = &__rq;
    rq->max_time_slice = MAX_TIME_SLICE;
    sched_class->init(rq);

    cprintf("sched class: %s\n", sched_class->name);
}

void wakeup_proc(struct proc_struct *proc)
{
    assert(proc->state != PROC_ZOMBIE);
    bool intr_flag;
    local_intr_save(intr_flag);
    {
        if (proc->state != PROC_RUNNABLE)
        {
            if (!list_empty(&proc->timer_link)) list_del_init(&proc->timer_link);
            proc->state = PROC_RUNNABLE;
            proc->wait_state = 0;
            proc->sched_waking = 1;
            if (proc != current)
            {
                sched_class_enqueue(proc);
                if (current == idleproc) current->need_resched = 1;
                else if (current != NULL && sched_class->check_preempt != NULL)
                    sched_class->check_preempt(rq, proc);
            }
        }
        else
        {
            warn("wakeup runnable process.\n");
        }
    }
    local_intr_restore(intr_flag);
}

//lab4 function3 2410764；Lab6 使用运行队列替代扫描全局进程表。
void schedule(void) {
    bool intr_flag; local_intr_save(intr_flag);
    account_current();
    current->need_resched = 0;
    if (current->state == PROC_RUNNABLE) sched_class_enqueue(current);
    struct proc_struct *next = sched_class_pick_next();
    if (next != NULL) sched_class_dequeue(next);
    else next = idleproc;
    next->runs++;
    next->sched_stamp = sched_clock();
    if (next != current) proc_run(next);
    local_intr_restore(intr_flag);
}
