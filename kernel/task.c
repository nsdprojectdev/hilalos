#include "task.h"
#include "arch.h"
#include "pmm.h"
#include "kmalloc.h"
#include "apic.h"
#include "smp.h"

void task_yield_asm(void);
void task_ap_resume_asm(task_t *t, u64 *saved_rsp);
void task_ap_return_asm(u64 saved_rsp);
extern volatile u64 tick;

#define STACK_SIZE  32768 /* remote reply path alone needs ~5.3KB (pkt+udp_tx+ip_tx frames) */

/* ------------------------------------------------------------------ *
 * Scheduler state (stage 2: tasks actually run on APs).
 *
 * One global circular ready list guarded by sched_spin.  Each
 * task has a home CPU (t->cpu, APIC id) assigned at create time
 * (least loaded online CPU).  A CPU may dispatch only tasks whose
 * home is itself and which are not already running elsewhere
 * (strict affinity; no migration yet).  cpu_current[apic_id]
 * names the running task per CPU; `current` mirrors the BSP's
 * for the preempt/yield asm, which now asks task_current()
 * directly so it is correct on every CPU.
 *
 * Locking: sched_lock() is a plain spinlock.  Timer preemption
 * is gated per CPU by preempt_disabled[] (the isr_preempt.S gate
 * reads this CPU's slot via its LAPIC id), so every process-
 * context lock section also raises its own CPU's disable count
 * (save/restore) to stop the timer nesting a second task_sched()
 * onto the same CPU while the spinlock is held (self-deadlock).
 * Lock sections entered from IRQ context (IF=0) need no flag.
 * Internal helpers suffixed _locked assume the spinlock is held
 * and never re-acquire it.
 * ------------------------------------------------------------------ */

task_t *current;                 /* BSP mirror of cpu_current[bsp] */
task_t *ready_head;
static task_t *ready_tail;
static u64 next_pid = 1;
int preempt_disabled[256];   /* per-CPU counts; asm gate reads own slot */

#define TASK_CPU_MAX 256
static task_t *cpu_current[TASK_CPU_MAX];
static volatile int sched_spin;
static int bsp_id_cached = -1;
static u64 ap_saved_rsp[TASK_CPU_MAX];   /* AP idle-loop stack to return to */
u64 cpu_run_counts[TASK_CPU_MAX];        /* test/diagnostic: increments per CPU */

int task_this_cpu(void) {
    if (!apic_is_enabled()) return bsp_id_cached >= 0 ? bsp_id_cached : 0;
    int id = (int)(apic_local_id() & 0xFF);
    if (bsp_id_cached < 0) bsp_id_cached = id;  /* first post-init caller is BSP */
    return id;
}

static int task_bsp_id(void) {
    if (bsp_id_cached < 0 && apic_is_enabled())
        bsp_id_cached = (int)(apic_local_id() & 0xFF);
    return bsp_id_cached >= 0 ? bsp_id_cached : 0;
}

task_t *task_current(void) {
    int me = task_this_cpu();
    task_t *c = cpu_current[me];
    if (!c && me != task_bsp_id()) c = cpu_current[task_bsp_id()];
    if (!c) c = current;
    return c;
}

static void task_set_current(task_t *t) {
    int me = task_this_cpu();
    t->cpu = (u64)me;        /* record homing (migration on steal) */
    cpu_current[me] = t;
    if (me == task_bsp_id()) current = t;
}

static void sched_lock(void) {
    while (__atomic_exchange_n((int*)&sched_spin, 1, __ATOMIC_ACQUIRE)) {
        arch_pause();
    }
}

static void sched_unlock(void) {
    __atomic_store_n((int*)&sched_spin, 0, __ATOMIC_RELEASE);
}

int task_preempt_disable(void) {
    int me = task_this_cpu();
    int prev = preempt_disabled[me];
    preempt_disabled[me] = prev + 1;
    return prev;
}

void task_preempt_restore(int prev) {
    preempt_disabled[task_this_cpu()] = prev;
}

int task_preempt_disabled(void) {
    return preempt_disabled[task_this_cpu()] > 0;
}

/* Process-context locked sections: raise this CPU's preempt
 * disable count too (see header comment). */
#define SCHED_ENTER_SAVE int _was_locked = task_preempt_disable(); sched_lock()
#define SCHED_LEAVE_RESTORE sched_unlock(); task_preempt_restore(_was_locked)

void task_init(void) {
    current = NULL;
    ready_head = NULL;
    ready_tail = NULL;
}

/* ------------------------------------------------------------ *
 * Picking rules (spinlock held).
 * A task may be dispatched on `cpu` iff: home is cpu, state is
 * RUNNABLE with a saved rsp, it is not running on any CPU
 * (cpu_current scan), and it is not the excluded task.
 * ------------------------------------------------------------ */
static int task_is_running_locked(task_t *t) {
    for (int i = 0; i < TASK_CPU_MAX; i++)
        if (cpu_current[i] == t) return 1;
    return 0;
}

static int task_runnable_here_locked(task_t *t) {
    return t->state == TASK_RUNNABLE && t->rsp && !task_is_running_locked(t);
}

/* Pick a dispatchable task for `cpu`: homed tasks first; with
 * allow_steal, any runnable not-running task (the caller then
 * records the migration via task_set_current). */
static task_t *task_pick_locked(int cpu, task_t *exclude, int allow_steal) {
    if (!ready_head) return NULL;
    task_t *t = ready_head;
    do {
        if (t != exclude && (int)t->cpu == cpu && task_runnable_here_locked(t))
            return t;
        t = t->next;
    } while (t != ready_head);
    if (!allow_steal) return NULL;
    t = ready_head;
    do {
        if (t != exclude && task_runnable_here_locked(t))
            return t;
        t = t->next;
    } while (t != ready_head);
    return NULL;
}

/* Home CPU for a new task: least loaded online CPU (BSP wins
 * ties).  Caller holds the spinlock.  Falls back to BSP when
 * SMP is not up yet. */
static int task_pick_home_locked(void) {
    u32 ids[16];
    int n = smp_online_apic_ids(ids, 16);
    int bsp = task_bsp_id();
    if (n <= 0) return bsp;
    int best = bsp, best_load = -1;
    for (int i = 0; i < n; i++) {
        int load = 0;
        if (ready_head) {
            task_t *t = ready_head;
            do {
                if ((int)t->cpu == (int)ids[i] && t->state != TASK_DEAD) load++;
                t = t->next;
            } while (t != ready_head);
        }
        if (best_load < 0 || load < best_load ||
            (load == best_load && (int)ids[i] == bsp)) {
            best = (int)ids[i];
            best_load = load;
        }
    }
    return best;
}

static void task_reap_locked(void);
static void task_sched_locked(void);

static void task_sched_locked(void) {
#if !defined(NO_REAP)
    if (ready_head) task_reap_locked();
#endif
    task_t *cur = task_current();
    if (!ready_head || !cur) return;
    int me = task_this_cpu();
    u32 tries = 0;
    task_t *t = cur->next;
    while (t && tries < 132) {
        if (t->state == TASK_RUNNABLE && t->rsp &&
            (int)t->cpu == me && !task_is_running_locked(t)) {
            task_set_current(t);
            return;
        }
        t = t->next;
        tries++;
    }
    /* Steal fallback DISABLED (allow_steal=0): with stealing on,
     * boot tasks pid1-3 intermittently vanish (reaped without
     * state writes hardened by watchpoint tests) and, combined
     * with the AP LAPIC timer, GP faults storm during bring-up.
     * Affinity dispatch works; revisit with hardware
     * watchpoints on task state/next fields.  See PORTING/DURUM. */
    t = task_pick_locked(me, cur, 0);
    if (t) task_set_current(t);
}

void task_sched(void) {
    SCHED_ENTER_SAVE;
    task_sched_locked();
    SCHED_LEAVE_RESTORE;
}

void task_yield(void) {
    if (task_preempt_disabled()) return;
    int prev = task_preempt_disable();
    task_yield_asm();            /* asm clears this CPU's slot mid-switch */
    task_preempt_restore(prev);
}

void task_preempt(void) {
    task_t *cur = task_current();
    if (!cur || !ready_head || task_preempt_disabled()) return;
    u64 saved_rsp;
    __asm__ volatile("movq %%rsp, %0" : "=r"(saved_rsp));
    cur->rsp = saved_rsp;
    task_sched();
    __asm__ volatile("movq %0, %%rsp" : : "r"(task_current()->rsp));
}

/* Switch to t's saved frame (pop regs + iretq).  Never returns. */
static void __attribute__((noreturn)) task_switch_to(task_t *t) {
    __asm__ volatile("movq %0, %%rsp" : : "r"(t->rsp) : "memory");
    __asm__ volatile(
        "popq %%rax\n"
        "popq %%rcx\n"
        "popq %%rdx\n"
        "popq %%rbx\n"
        "popq %%rbp\n"
        "popq %%rsi\n"
        "popq %%rdi\n"
        "popq %%r8\n"
        "popq %%r9\n"
        "popq %%r10\n"
        "popq %%r11\n"
        "popq %%r12\n"
        "popq %%r13\n"
        "popq %%r14\n"
        "popq %%r15\n"
        "addq $8, %%rsp\n"
        "iretq\n"
        : : : "memory"
    );
    __builtin_unreachable();
}

static void task_exit(void) {
    task_t *me = task_current();
    int mycpu = task_this_cpu();
    if (me) me->state = TASK_DEAD;
    preempt_disabled[task_this_cpu()] = 1;  /* dead task never resumes: hold gate */
    for (;;) {
        task_t *t = NULL;
        sched_lock();
        t = task_pick_locked(mycpu, me, 0);
        if (t) task_set_current(t);
        sched_unlock();
        if (t) task_switch_to(t);
        if (mycpu != task_bsp_id()) {
            /* claim cleared before re-entering the idle loop so a
             * timer interrupt there finds no current task */
            sched_lock();
            cpu_current[mycpu & 0xFF] = NULL;
            sched_unlock();
            task_ap_return_asm(ap_saved_rsp[mycpu & 0xFF]);
        }
        /* BSP with no successor: keep scanning (tasks may wake
         * via interrupts); back off briefly between attempts. */
        u64 t0 = tick;
        while (tick - t0 < 2) arch_pause();
    }
}

void task_exit_cleanup(void) {
    task_exit();
}

/* Unlink DEAD tasks (never the caller's current).  Caller holds
 * the spinlock.  Mirrors the original reap logic. */
static void task_reap_locked(void) {
    task_t *cur = task_current();
    task_t *t, *prev, *next, *w;
    int n, m;
    if (!ready_head || !cur) return;
    /* Find true tail (node whose next == head); bounded. */
    prev = NULL;
    w = ready_head;
    for (m = 0; m < 132; m++) {
        if (!w || !w->next) return;
        if (w->next == ready_head) { prev = w; break; }
        w = w->next;
    }
    if (!prev) return;
    ready_tail = prev;
    /* Single pass: unlink DEAD tasks (never current). */
    t = ready_head;
    for (n = 0; n < 132; n++) {
        if (!t) { ready_tail = prev; return; }
        next = t->next;
        if (t->state == TASK_DEAD && t != cur) {
            if (next == t) {
                if (t->stack_addr) pmm_free(t->stack_addr);
                pmm_free((u64)t);
                ready_head = NULL;
                ready_tail = NULL;
                return;
            }
            if (t == ready_head) ready_head = next;
            if (t == ready_tail) ready_tail = prev;
            prev->next = next;
            if (t->stack_addr) pmm_free(t->stack_addr);
            pmm_free((u64)t);
            t = next;
            if (t == ready_head) break;
            continue;
        }
        prev = t;
        t = next;
        if (t == ready_head) break;
    }
    ready_tail = prev;
}

void task_reap(void) {
    SCHED_ENTER_SAVE;
    task_reap_locked();
    SCHED_LEAVE_RESTORE;
}

void task_go(void (*entry)(void)) {
    task_t *t = (task_t*)pmm_alloc();
    if (!t) return;

    t->pid = next_pid++;
    t->state = TASK_RUNNABLE;
    t->next = NULL;
    t->msg_head = t->msg_tail = NULL;

    if (entry) {
        u64 sp_addr = pmm_alloc_n(STACK_SIZE / 4096);
        if (!sp_addr) { pmm_free((u64)t); return; }
        t->stack_addr = sp_addr;
        u64 *sp = (u64*)(sp_addr + STACK_SIZE);

        *--sp = 0x10;
        *--sp = sp_addr + STACK_SIZE;
        *--sp = 0x202;
        *--sp = 0x08;
        *--sp = (u64)entry;
        *--sp = 0;
        for (int i = 0; i < 15; i++) *--sp = 0;
        t->rsp = (u64)sp;
    } else {
        t->stack_addr = 0;
        t->rsp = 0;
    }

    SCHED_ENTER_SAVE;
    t->cpu = (u64)task_pick_home_locked();
    if (!ready_head) {
        ready_head = ready_tail = t;
        t->next = t;
        task_set_current(t);
    } else {
        ready_tail->next = t;
        t->next = ready_head;
        ready_tail = t;
    }
    SCHED_LEAVE_RESTORE;
}

task_t *task_create(void (*entry)(void)) {
    int was_locked = task_preempt_disable();
    task_t *t = (task_t*)pmm_alloc();
    if (!t) { task_preempt_restore(was_locked); return NULL; }

    u64 sp_addr = pmm_alloc_n(STACK_SIZE / 4096);
    if (!sp_addr) { pmm_free((u64)t); task_preempt_restore(was_locked); return NULL; }
    t->stack_addr = sp_addr;

    u64 *sp = (u64*)(sp_addr + STACK_SIZE);

    *--sp = 0x10;                             // SS (GDT_DATA ring 0)
    *--sp = sp_addr + STACK_SIZE;             // saved RSP = top of stack
    *--sp = 0x202;                            // RFLAGS (IF=1)
    *--sp = 0x08;                             // CS (GDT_CODE64)
    *--sp = (u64)entry;                       // RIP
    *--sp = 0;                                // flag = 0 (initial start)
    for (int i = 0; i < 15; i++) *--sp = 0;  // regs: RAX..R15

    t->rsp = (u64)sp;
    t->pid = next_pid++;
    t->state = TASK_RUNNABLE;
    t->next = NULL;
    t->msg_head = t->msg_tail = NULL;

    sched_lock();
    t->cpu = (u64)task_pick_home_locked();
    ready_tail->next = t;
    t->next = ready_head;
    ready_tail = t;
    sched_unlock();

    task_preempt_restore(was_locked);
    return t;
}

u64 task_get_pid(void) {
    task_t *c = task_current();
    return c ? c->pid : 0;
}

static task_t *task_find_locked(u64 pid) {
    task_t *t = ready_head;
    if (!t) return NULL;
    do {
        if (t->pid == pid) return t;
        t = t->next;
    } while (t != ready_head);
    return NULL;
}

task_t *task_find(u64 pid) {
    SCHED_ENTER_SAVE;
    task_t *t = task_find_locked(pid);
    SCHED_LEAVE_RESTORE;
    return t;
}

/* Mark a task dead; task_reap() (via task_sched) frees its stack+struct.
 * Returns 0 ok, -1 no such pid, -2 cannot kill the running task. */
int task_kill(u64 pid) {
    SCHED_ENTER_SAVE;
    task_t *t = task_find_locked(pid);
    int rc;
    if (!t) rc = -1;
    else if (t == task_current()) rc = -2;
    else if (t->state == TASK_DEAD) rc = -3;
    else { t->state = TASK_DEAD; rc = 0; }
    SCHED_LEAVE_RESTORE;
    return rc;
}

typedef struct msg {
    u64 from;
    u64 data[4];
    struct msg *next;
} msg_t;

int task_send(u64 pid, u64 a, u64 b, u64 c, u64 d) {
    msg_t *m = kmalloc(sizeof(msg_t));
    if (!m) return -1;
    m->data[0] = a; m->data[1] = b; m->data[2] = c; m->data[3] = d;
    m->next = NULL;
    SCHED_ENTER_SAVE;
    task_t *dst = task_find_locked(pid);
    int rc = 0;
    if (!dst || dst->state != TASK_RUNNABLE) rc = -1;
    else {
        m->from = task_get_pid();
        if (!dst->msg_head) {
            dst->msg_head = dst->msg_tail = m;
        } else {
            ((msg_t*)dst->msg_tail)->next = m;
            dst->msg_tail = m;
        }
    }
    SCHED_LEAVE_RESTORE;
    if (rc < 0) kfree(m);
    return rc;
}

int task_recv(u64 *from, u64 *a, u64 *b, u64 *c, u64 *d) {
    SCHED_ENTER_SAVE;
    task_t *cur = task_current();
    msg_t *m = NULL;
    int rc = -1;
    if (cur && cur->msg_head) {
        m = (msg_t*)cur->msg_head;
        cur->msg_head = m->next;
        if (!cur->msg_head) cur->msg_tail = NULL;
        if (from) *from = m->from;
        if (a) *a = m->data[0];
        if (b) *b = m->data[1];
        if (c) *c = m->data[2];
        if (d) *d = m->data[3];
        rc = 0;
    }
    SCHED_LEAVE_RESTORE;
    if (m) kfree(m);
    return rc;
}

void task_foreach(task_cb_t cb, void *ctx) {
    SCHED_ENTER_SAVE;
    if (ready_head) {
        task_t *t = ready_head;
        do {
            cb(t->pid, t->state, ctx);
            t = t->next;
        } while (t != ready_head);
    }
    SCHED_LEAVE_RESTORE;
}

u64 task_msg_count(u64 pid) {
    SCHED_ENTER_SAVE;
    task_t *t = task_find_locked(pid);
    u64 n = 0;
    if (t && t->msg_head) {
        msg_t *m = (msg_t*)t->msg_head;
        while (m) { n++; m = m->next; }
    }
    SCHED_LEAVE_RESTORE;
    return n;
}

/* ------------------------------------------------------------ *
 * AP dispatch (called from smp.c ap_entry64 loop).
 * ------------------------------------------------------------ */

/* True iff `rsp` lies inside t's kernel stack.  The AP timer
 * handler uses this to avoid saving the idle-loop rsp into a
 * claimed-but-not-yet-resumed task's rsp field. */
int task_rsp_on_stack(task_t *t, u64 rsp) {
    if (!t || !t->stack_addr) return 0;
    return rsp >= t->stack_addr && rsp <= t->stack_addr + STACK_SIZE;
}

/* Pick and claim the next task homed on this AP (or NULL). */
task_t *task_pick_for_cpu(int cpu) {
    SCHED_ENTER_SAVE;
    task_t *t = task_pick_locked(cpu, NULL, 0);
    if (t) task_set_current(t);
    SCHED_LEAVE_RESTORE;
    return t;
}

/* Switch to t on this AP.  Returns only after t exits with no
 * successor here (via task_ap_return_asm in task_exit). */
void task_ap_resume(task_t *t) {
    int me = task_this_cpu();
    task_ap_resume_asm(t, &ap_saved_rsp[me & 0xFF]);
}
