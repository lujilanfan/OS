#ifndef __KERN_SCHEDULE_SCHED_H__
#define __KERN_SCHEDULE_SCHED_H__

#include <defs.h>
#include <list.h>
#include <skew_heap.h>
#include <rbtree.h>

#ifndef MAX_TIME_SLICE
#define MAX_TIME_SLICE 5
#endif

#define SCHED_RR 0
#define SCHED_STRIDE 1
#define SCHED_FIFO 2
#define SCHED_SJF 3
#define SCHED_SRTF 4
#define SCHED_PRIORITY 5
#define SCHED_MLFQ 6
#define SCHED_CFS 7
#ifndef SCHED_POLICY
#define SCHED_POLICY SCHED_STRIDE
#endif
#define BIG_STRIDE 0x7fffffffU

struct proc_struct;

struct run_queue;

// The introduction of scheduling classes is borrrowed from Linux, and makes the
// core scheduler quite extensible. These classes (the scheduler modules) encapsulate
// the scheduling policies.
struct sched_class
{
    // the name of sched_class
    const char *name;
    // Init the run queue
    void (*init)(struct run_queue *rq);
    // put the proc into runqueue, and this function must be called with rq_lock
    void (*enqueue)(struct run_queue *rq, struct proc_struct *proc);
    // get the proc out runqueue, and this function must be called with rq_lock
    void (*dequeue)(struct run_queue *rq, struct proc_struct *proc);
    // choose the next runnable task
    struct proc_struct *(*pick_next)(struct run_queue *rq);
    // dealer of the time-tick
    void (*proc_tick)(struct run_queue *rq, struct proc_struct *proc);
    /* Optional accounting hook; delta is actual rdtime cycles, not dispatches. */
    void (*account)(struct run_queue *rq, struct proc_struct *proc, uint64_t delta);
    void (*check_preempt)(struct run_queue *rq, struct proc_struct *proc);
    /* for SMP support in the future
     *  load_balance
     *     void (*load_balance)(struct rq* rq);
     *  get some proc from this rq, used in load_balance,
     *  return value is the num of gotten proc
     *  int (*get_proc)(struct rq* rq, struct proc* procs_moved[]);
     */
};

struct run_queue
{
    list_entry_t run_list;
    unsigned int proc_num;
    int max_time_slice;
    // For lab6 only
    skew_heap_entry_t *lab6_run_pool;
    uint32_t stride_floor;
    uint64_t epoch;
    struct rb_root cfs_tree;
    struct rb_node *cfs_leftmost;
    uint64_t cfs_min_vruntime, cfs_weight;
};

void sched_init(void);
void wakeup_proc(struct proc_struct *proc);
void schedule(void);
void sched_class_proc_tick(struct proc_struct *proc);
uint64_t sched_clock(void);
uint64_t sched_cpu_time(void);
int sched_set_burst(uint32_t msec);
void sched_account_current(void);
int sched_sleep(uint32_t msec);
#endif /* !__KERN_SCHEDULE_SCHED_H__ */
