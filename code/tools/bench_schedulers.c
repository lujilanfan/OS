/* Discrete-tick driver of the production C policies; no QEMU timing claims. */
#include <defs.h>
#include <proc.h>
#include <sched.h>
#include <default_sched.h>
#include <clock.h>
#include <assert.h>
#include <string.h>
#include <stdio.h>
extern uint64_t host_now;
static struct proc_struct jobs[5], idle;
static struct sched_class *classes[] = {&default_sched_class,&stride_sched_class,
    &fifo_sched_class,&sjf_sched_class,&srtf_sched_class,&priority_sched_class,
    &mlfq_sched_class,&cfs_sched_class};
static const char *names[] = {"rr","stride","fifo","sjf","srtf","priority","mlfq","cfs"};
static const int bursts[] = {30,3,6,2,9};
static void run(int policy, int quantum, int staggered, int fixed) {
    struct sched_class *c = classes[policy]; struct run_queue rq;
    int first[5],finish[5],service[5]={0},arrivals[5];
    memset(jobs,0,sizeof(jobs));memset(&rq,0,sizeof(rq));
    current=NULL;idleproc=&idle;host_now=0;rq.max_time_slice=quantum;c->init(&rq);
    for(int i=0;i<5;i++) {
        jobs[i].pid=i+10;jobs[i].lab6_priority=i+1;
        jobs[i].sched_burst=jobs[i].sched_remaining=(uint64_t)(fixed?10000:bursts[i])*(CLOCK_FREQ/TIMER_HZ);
        jobs[i].sched_waking=1;list_init(&jobs[i].run_link);skew_heap_init(&jobs[i].lab6_run_pool);
        first[i]=finish[i]=-1;arrivals[i]=staggered?(i==0?0:3*i+2):0;
    }
    int completed=0,dispatches=0,switches=0;struct proc_struct *last=NULL;
    for(int t=0;t<(fixed?3000:2000);t++) {
        host_now=(uint64_t)t*(CLOCK_FREQ/TIMER_HZ);
        for(int i=0;i<5;i++) if(arrivals[i]==t) {
            jobs[i].state=PROC_RUNNABLE;c->enqueue(&rq,&jobs[i]);
            if(current && c->check_preempt)c->check_preempt(&rq,&jobs[i]);
        }
        if(!current || current->need_resched) {
            if(current && current->state==PROC_RUNNABLE)c->enqueue(&rq,current);
            struct proc_struct *next=c->pick_next(&rq);
            if(next)c->dequeue(&rq,next);
            current=next;dispatches++;
            if(current!=last){switches++;last=current;}
            if(current){current->need_resched=0;int i=current-jobs;if(first[i]<0)first[i]=t;}
        }
        if(!current)continue;
        int i=current-jobs;service[i]++;
        uint64_t delta=CLOCK_FREQ/TIMER_HZ;
        current->sched_runtime+=delta;current->sched_remaining-=delta;host_now+=delta;
        if(c->account)c->account(&rq,current,delta);
        if(!fixed && service[i]==bursts[i]) {
            finish[i]=t+1;current->state=PROC_ZOMBIE;current=NULL;completed++;
            if(completed==5)break;
        } else c->proc_tick(&rq,current);
    }
    if(!fixed) assert(completed==5);
    double response=0,turnaround=0,waiting=0,total=0,square=0,normalized=0,normsquare=0;
    for(int i=0;i<5;i++) {
        /* A task that never ran is right-censored at the 30 s horizon. */
        response+=(first[i]<0 ? 3000 : first[i])-arrivals[i];
        if(!fixed){turnaround+=finish[i]-arrivals[i];waiting+=finish[i]-arrivals[i]-bursts[i];}
        total+=service[i];square+=(double)service[i]*service[i];
        double v=(double)service[i]/(i+1);normalized+=v;normsquare+=v*v;
    }
    if(policy==2 && !staggered && !fixed)assert(turnaround==193);
    if(policy==3 && !staggered && !fixed)assert(turnaround==88);
    cprintf("%s,%s,%d,%.3f,",
        fixed?"steady":staggered?"staggered":"mixed",names[policy],quantum,
        response*2);
    if(fixed)cprintf(",,");else cprintf("%.3f,%.3f,",turnaround*2,waiting*2);
    cprintf("%d,%d,%.6f,%.6f,%d,%d,%d,%d,%d\n",switches,dispatches,
        total*total/(5*square),normalized*normalized/(5*normsquare),
        service[0],service[1],service[2],service[3],service[4]);
}
int main(void) {
    cprintf("workload,policy,quantum_ticks,response_ms,turnaround_ms,waiting_ms,switches,dispatches,jain_equal,jain_weighted,cpu0_ticks,cpu1_ticks,cpu2_ticks,cpu3_ticks,cpu4_ticks\n");
    for(int p=0;p<8;p++){run(p,5,0,0);run(p,5,1,0);run(p,5,0,1);}
    int q[]={1,2,10,20};for(int i=0;i<4;i++)run(0,q[i],0,0);
    return 0;
}
