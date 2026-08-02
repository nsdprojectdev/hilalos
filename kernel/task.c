#include "task.h"
#include "pmm.h"
#include "kmalloc.h"

void task_yield_asm(void);

#define STACK_SIZE  4096

task_t *current;
task_t *ready_head;
static task_t *ready_tail;
static u64 next_pid = 1;
int sched_locked;

void task_init(void) {
    current = NULL;
    ready_head = NULL;
    ready_tail = NULL;
    sched_locked = 0;
}

void task_sched(void) {
    if (ready_head) task_reap();
    if (!ready_head || !current) return;
    u32 tries = 0;
    task_t *t = current->next;
    while (t && tries < 100) {
        if (t->state == TASK_RUNNABLE && t->rsp) {
            current = t;
            return;
        }
        t = t->next;
        tries++;
    }
}

void task_yield(void) {
    if (sched_locked) return;
    sched_locked = 1;
    task_yield_asm();
    sched_locked = 0;
}

void task_preempt(void) {
    if (!current || !ready_head || sched_locked) return;
    u64 saved_rsp;
    __asm__ volatile("movq %%rsp, %0" : "=r"(saved_rsp));
    current->rsp = saved_rsp;
    task_sched();
    __asm__ volatile("movq %0, %%rsp" : : "r"(current->rsp));
}

static void task_exit(void) {
    if (current) current->state = TASK_DEAD;
    while (1) {
        task_t *t = ready_head;
        if (!t) { __asm__("cli; hlt"); }
        u32 tries = 0;
        while (t && tries < 100 && (!t->rsp || t->state != TASK_RUNNABLE)) {
            t = t->next;
            tries++;
        }
        if (t && t->state == TASK_RUNNABLE && t->rsp) {
            current = t;
            __asm__ volatile("movq %0, %%rsp" : : "r"(current->rsp) : "memory");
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
        __asm__("pause");
    }
}

void task_exit_cleanup(void) {
    task_exit();
}
void task_reap(void) {    if (!ready_head) return;    task_t **pp = &ready_head;    int restarted;    do {        restarted = 0;        pp = &ready_head;        while (*pp) {            task_t *t = *pp;            if (t->state == TASK_DEAD && t != current) {                task_t *next = t->next;                *pp = (next == t) ? NULL : next;                if (t->stack_addr) pmm_free(t->stack_addr);                pmm_free((u64)t);                if (!*pp) { ready_head = ready_tail = NULL; break; }                restarted = 1;                break;            }            if ((*pp)->next == ready_head) break;            pp = &(*pp)->next;        }    } while (restarted && ready_head);    if (ready_head) {        task_t *t = ready_head;        while (t->next != ready_head) t = t->next;        ready_tail = t;    }}

void task_go(void (*entry)(void)) {
    task_t *t = (task_t*)pmm_alloc();
    if (!t) return;

    t->pid = next_pid++;
    t->state = TASK_RUNNABLE;
    t->next = NULL;
    t->msg_head = t->msg_tail = NULL;

    if (entry) {
        u64 sp_addr = pmm_alloc();
        if (!sp_addr) { pmm_free((u64)t); return; }
        t->stack_addr = sp_addr;
        u64 *sp = (u64*)(sp_addr + STACK_SIZE);

        *--sp = 0x10;                             // SS (GDT_DATA ring 0)
        *--sp = sp_addr + STACK_SIZE;              // saved RSP = top of stack
        *--sp = 0x202;                            // RFLAGS (IF=1)
        *--sp = 0x08;                             // CS (GDT_CODE64)
        *--sp = (u64)entry;                       // RIP
        *--sp = 0;                                // flag = 0 (initial start)
        for (int i = 0; i < 15; i++) *--sp = 0;  // regs: RAX..R15
        t->rsp = (u64)sp;
    } else {
        t->rsp = 0;
    }

    if (!ready_head) {
        ready_head = ready_tail = current = t;
        t->next = t;
    } else {
        ready_tail->next = t;
        t->next = ready_head;
        ready_tail = t;
    }
}

task_t *task_create(void (*entry)(void)) {
    task_t *t = (task_t*)pmm_alloc();
    if (!t) return NULL;

    u64 sp_addr = pmm_alloc();
    if (!sp_addr) { pmm_free((u64)t); return NULL; }
    t->stack_addr = sp_addr;

    u64 *sp = (u64*)(sp_addr + STACK_SIZE);

    *--sp = 0x10;                             // SS (GDT_DATA ring 0)
    *--sp = sp_addr + STACK_SIZE;              // saved RSP = top of stack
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

    ready_tail->next = t;
    t->next = ready_head;
    ready_tail = t;

    return t;
}

u64 task_get_pid(void) {
    return current ? current->pid : 0;
}

task_t *task_find(u64 pid) {
    task_t *t = ready_head;
    if (!t) return NULL;
    do {
        if (t->pid == pid) return t;
        t = t->next;
    } while (t != ready_head);
    return NULL;
}

typedef struct msg {
    u64 from;
    u64 data[4];
    struct msg *next;
} msg_t;

int task_send(u64 pid, u64 a, u64 b, u64 c, u64 d) {
    task_t *dst = task_find(pid);
    if (!dst || dst->state != TASK_RUNNABLE) return -1;
    msg_t *m = kmalloc(sizeof(msg_t));
    if (!m) return -1;
    m->from = task_get_pid();
    m->data[0] = a; m->data[1] = b; m->data[2] = c; m->data[3] = d;
    m->next = NULL;
    if (!dst->msg_head) {
        dst->msg_head = dst->msg_tail = m;
    } else {
        ((msg_t*)dst->msg_tail)->next = m;
        dst->msg_tail = m;
    }
    return 0;
}

int task_recv(u64 *from, u64 *a, u64 *b, u64 *c, u64 *d) {
    if (!current || !current->msg_head) return -1;
    msg_t *m = (msg_t*)current->msg_head;
    current->msg_head = m->next;
    if (!current->msg_head) current->msg_tail = NULL;
    if (from) *from = m->from;
    if (a) *a = m->data[0];
    if (b) *b = m->data[1];
    if (c) *c = m->data[2];
    if (d) *d = m->data[3];
    kfree(m);
    return 0;
}

void task_foreach(task_cb_t cb, void *ctx) {
    if (!ready_head) return;
    task_t *t = ready_head;
    do {
        cb(t->pid, t->state, ctx);
        t = t->next;
    } while (t != ready_head);
}

u64 task_msg_count(u64 pid) {
    task_t *t = task_find(pid);
    if (!t || !t->msg_head) return 0;
    u64 n = 0;
    msg_t *m = (msg_t*)t->msg_head;
    while (m) { n++; m = m->next; }
    return n;
}
