#include "task.h"
#include "pmm.h"
#include "kmalloc.h"
#include "apic.h"

void task_yield_asm(void);

#define STACK_SIZE  32768 /* remote reply path alone needs ~5.3KB (pkt+udp_tx+ip_tx frames) */

/* ------------------------------------------------------------------ *
 * Scheduler state.
 *
 * One global circular ready list guarded by sched_spin.  The
 * running task per CPU lives in cpu_current[] indexed by APIC id.
 * `current` is kept as a mirror of the BSP's running task because
 * the preempt/yield asm (isr_preempt.S) reads it on the BSP timer
 * path; BSP switches update both.  APs have no PIT timer, so the
 * asm paths that read `current` only ever run on the BSP today.
 *
 * Locking: sched_lock() is a plain spinlock.  Because timer
 * preemption on the BSP is gated only by the `sched_locked` flag,
 * every process-context lock section also raises sched_locked
 * (save/restore) so the timer cannot nest a second task_sched()
 * onto the same CPU while the spinlock is held (self-deadlock).
 * Lock sections entered from IRQ context (IF=0) need no flag.
 * Internal helpers suffixed _locked assume the spinlock is held
 * and never re-acquire it.
 * ------------------------------------------------------------------ */

task_t *current;                 /* BSP mirror (see above) */
task_t *ready_head;
static task_t *ready_tail;
static u64 next_pid = 1;
int sched_locked;

#define TASK_CPU_MAX 256
static task_t *cpu_current[TASK_CPU_MAX];
static volatile int sched_spin;
static int bsp_id_cached = -1;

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
    cpu_current[me] = t;
    if (me == task_bsp_id()) current = t;
}

static void sched_lock(void) {
    while (__atomic_exchange_n((int*)&sched_spin, 1, __ATOMIC_ACQUIRE)) {
        __asm__ volatile("pause" ::: "memory");
    }
}

static void sched_unlock(void) {
    __atomic_store_n((int*)&sched_spin, 0, __ATOMIC_RELEASE);
}

/* Process-context locked sections: raise the preempt gate too. */
#define SCHED_ENTER_SAVE int _was_locked = sched_locked; sched_locked = 1; sched_lock()
#define SCHED_LEAVE_RESTORE sched_unlock(); sched_locked = _was_locked

void task_init(void) {
    current = NULL;
    ready_head = NULL;
    ready_tail = NULL;
    sched_locked = 0;
}

static void task_reap_locked(void);
static void task_sched_locked(void);

static void task_sched_locked(void) {
#if !defined(NO_REAP)
    if (ready_head) task_reap_locked();
#endif
    task_t *cur = task_current();
    if (!ready_head || !cur) return;
    u32 tries = 0;
    task_t *t = cur->next;
    while (t && tries < 100) {
        if (t->state == TASK_RUNNABLE && t->rsp) {
            task_set_current(t);
            return;
        }
        t = t->next;
        tries++;
    }
}

void task_sched(void) {
    SCHED_ENTER_SAVE;
    task_sched_locked();
    SCHED_LEAVE_RESTORE;
}

void task_yield(void) {
    if (sched_locked) return;
    sched_locked = 1;
    task_yield_asm();
    sched_locked = 0;
}

void task_preempt(void) {
    task_t *cur = task_current();
    if (!cur || !ready_head || sched_locked) return;
    u64 saved_rsp;
    __asm__ volatile("movq %%rsp, %0" : "=r"(saved_rsp));
    cur->rsp = saved_rsp;
    task_sched();
    __asm__ volatile("movq %0, %%rsp" : : "r"(task_current()->rsp));
}

static void task_exit(void) {
    task_t *me = task_current();
    if (me) me->state = TASK_DEAD;
    sched_locked = 1;               /* dead task never resumes: hold gate */
    while (1) {
        task_t *t = NULL;
        sched_lock();
        task_t *h = ready_head;
        if (h) {
            u32 tries = 0;
            task_t *c = h;
            do {
                if (c->state == TASK_RUNNABLE && c->rsp && c != me) { t = c; break; }
                c = c->next;
                tries++;
            } while (c && c != h && tries < 132);
        }
        if (t) task_set_current(t);
        sched_unlock();
        if (!t) { __asm__("cli; hlt"); }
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
    t->cpu = (u64)task_this_cpu();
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
    int was_locked = sched_locked;
    sched_locked = 1;
    task_t *t = (task_t*)pmm_alloc();
    if (!t) { sched_locked = was_locked; return NULL; }

    u64 sp_addr = pmm_alloc_n(STACK_SIZE / 4096);
    if (!sp_addr) { pmm_free((u64)t); sched_locked = was_locked; return NULL; }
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
    t->cpu = (u64)task_this_cpu();
    t->state = TASK_RUNNABLE;
    t->next = NULL;
    t->msg_head = t->msg_tail = NULL;

    sched_lock();
    ready_tail->next = t;
    t->next = ready_head;
    ready_tail = t;
    sched_unlock();

    sched_locked = was_locked;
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
