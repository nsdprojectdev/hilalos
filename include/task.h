#ifndef TASK_H
#define TASK_H

#include "hilalos.h"

#define TASK_DEAD     0
#define TASK_RUNNABLE 1

typedef struct task {
    u64 rsp;
    u64 pid;
    u64 stack_addr;
    int state;
    u64 cpu;                    /* home CPU (APIC id), set at create */
    struct task *next;
    void *msg_head;
    void *msg_tail;
} task_t;

extern task_t *current;         /* BSP mirror of cpu_current[bsp] */
extern u64 cpu_run_counts[256]; /* diagnostic per-CPU counters */
int task_this_cpu(void);
task_t *task_current(void);
int task_preempt_disable(void);
void task_preempt_restore(int prev);
int task_preempt_disabled(void);
task_t *task_pick_for_cpu(int cpu);
void task_ap_resume(task_t *t);
int task_rsp_on_stack(task_t *t, u64 rsp);
void task_sched(void);
void task_init(void);
void task_go(void (*entry)(void));
task_t *task_create(void (*entry)(void));
void task_yield(void);
void task_exit_cleanup(void);
void task_preempt(void);
void task_reap(void);
u64 task_get_pid(void);
task_t *task_find(u64 pid);
int task_kill(u64 pid);
int task_send(u64 pid, u64 a, u64 b, u64 c, u64 d);
int task_recv(u64 *from, u64 *a, u64 *b, u64 *c, u64 *d);
u64 task_msg_count(u64 pid);
typedef void (*task_cb_t)(u64 pid, int state, void *ctx);
void task_foreach(task_cb_t cb, void *ctx);

#endif