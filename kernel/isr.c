#include "isr.h"
#include "arch.h"
#include "idt.h"
#include "io.h"
#include "pic.h"
#include "apic.h"
#include "keyboard.h"
#include "mouse.h"
#include "task.h"
#include "panic.h"
#include "syscall.h"
#include "paging.h"
#include "pmm.h"
#include "mm.h"
#include "net.h"
#include "devfs.h"
#include "ipc.h"
#include "vfs.h"

__attribute__((interrupt)) void isr_div (void *f) { (void)f; panic("DIV 0"); }
__attribute__((interrupt)) void isr_debug(void *f) { (void)f; panic("DEBUG"); }
__attribute__((interrupt)) void isr_nmi (void *f) { (void)f; panic("NMI"); }
__attribute__((interrupt)) void isr_bp  (void *f) { (void)f; panic("BP"); }
__attribute__((interrupt)) void isr_of  (void *f) { (void)f; panic("OVERFLOW"); }
__attribute__((interrupt)) void isr_br  (void *f) { (void)f; panic("BOUND"); }
static void ud_dump_all(u64 *hw) {
    { extern void ser_puts(const char *); extern void ser_hex(u64); extern void ser_putc(char);
      ser_puts("UD RIP="); ser_hex(hw[0]); ser_puts(" CS="); ser_hex(hw[1] & 0xFFFF);
      ser_puts(" RFL="); ser_hex(hw[2]); ser_puts(" RSP="); ser_hex(hw[3]); ser_puts(" SS="); ser_hex(hw[4] & 0xFFFF); ser_putc('\n');
      ser_puts("UDSTACK:");
      for (int i = -8; i < 12; i++) { ser_putc(' '); ser_hex(*(u64*)(hw[3] + i*8)); }
      ser_putc('\n');
      extern volatile u64 tick;
      ser_puts("TICK="); ser_hex(tick); ser_putc('\n');
      extern volatile u64 preempt_log[12][4];
      ser_puts("PLOG:\n");
      for (int i = 0; i < 12; i++) {
          if (!preempt_log[i][0]) break;
          ser_puts("  "); ser_dec(i);
          ser_puts(" t="); ser_hex(preempt_log[i][0]);
          ser_puts(" irip="); ser_hex(preempt_log[i][1]);
          ser_puts(" sav="); ser_hex(preempt_log[i][2]);
          ser_puts(" frsp="); ser_hex(preempt_log[i][3]);
          ser_putc('\n');
      }
      u64 tyb = (u64)(u64*)task_yield - 0x20;
      ser_puts("UDC"); ser_hex(tyb); ser_puts(":");
      for (int g = 0; g < 11; g++) {
          if (g) ser_puts("\nUDC+10:");
          for (int i = 0; i < 16; i++) {
              u8 b = *(u8*)(tyb + g*16 + i);
              ser_putc("0123456789ABCDEF"[b >> 4]);
              ser_putc("0123456789ABCDEF"[b & 0xF]);
              ser_putc(' ');
          }
      }
      ser_putc('\n');
      extern volatile u64 text_watch[8][8];
      ser_puts("WATCH:\n");
      for (int i = 0; i < 8; i++) {
          ser_puts("  t="); ser_hex(text_watch[i][0]);
          for (int j = 1; j < 8; j++) { ser_putc(' '); ser_hex(text_watch[i][j]); }
          ser_putc('\n');
      }
      extern volatile u64 text_watch_latch[2];
      extern volatile u64 text_watch_lastgood[5];
      ser_puts("LATCH t="); ser_hex(text_watch_latch[0]);
      ser_puts(" cur="); ser_hex(text_watch_latch[1]); ser_putc('\n');
      ser_puts("LASTGOOD:");
      for (int j = 0; j < 5; j++) { ser_putc(' '); ser_hex(text_watch_lastgood[j]); }
      ser_putc('\n');
      extern volatile u64 resume_log[32][5];
      extern volatile u64 resume_idx;
      ser_puts("RESUMELOG:\n");
      u64 rstart = resume_idx & 31;
      for (int k = 0; k < 32; k++) {
          int i = (rstart + k) & 31;
          if (!resume_log[i][0]) continue;
          ser_puts("  "); ser_dec(i);
          ser_puts(" t="); ser_hex(resume_log[i][0]);
          ser_puts(" rip="); ser_hex(resume_log[i][1]);
          ser_puts(" rsp="); ser_hex(resume_log[i][2]);
          ser_puts(" flag="); ser_hex(resume_log[i][3]);
          ser_puts(" faddr="); ser_hex(resume_log[i][4]);
          ser_putc('\n');
      }
      ser_puts("BSSV:");
      for (int i = 0; i < 128; i++) { ser_putc(' '); ser_hex(*(u64*)((u64)preempt_log + i*8)); }
      ser_putc('\n');
      ser_puts("T1RAW:");
      for (int i = 0; i < 8; i++) { ser_putc(' '); ser_hex(*(u64*)(0x82000ULL + i*8)); }
      ser_putc('\n');
      ser_puts("T2RAW:");
      for (int i = 0; i < 8; i++) { ser_putc(' '); ser_hex(*(u64*)(0x84000ULL + i*8)); }
      ser_putc('\n');
      ser_puts("T3RAW:");
      for (int i = 0; i < 8; i++) { ser_putc(' '); ser_hex(*(u64*)(0x86000ULL + i*8)); }
      ser_putc('\n');
      extern task_t *current;
      extern task_t *ready_head;
      ser_puts("CUR="); ser_hex((u64)current);
      ser_puts(" HEAD="); ser_hex((u64)ready_head); ser_putc('\n');
      if (ready_head) {
          task_t *t = ready_head;
          for (int i = 0; i < 4 && t; i++) {
              if ((u64)t < 0x80000ULL || (u64)t > 0x1000000ULL) { ser_puts("BADT\n"); break; }
              ser_puts("T[");
              ser_dec(t->pid); ser_puts("] st="); ser_dec(t->state);
              ser_puts(" rsp="); ser_hex(t->rsp);
              ser_puts(" next="); ser_hex((u64)t->next); ser_putc('\n');
              if (t->next == ready_head) break;
              t = t->next;
          }
      }
      ser_puts("INITFR:");
      for (int i = 0; i < 21; i++) { ser_putc(' '); ser_hex(*(u64*)((u64)(u64*)0x83F58 + i*8)); }
      ser_putc('\n'); }
}
static void fork_child_fault_exit(void);

__attribute__((interrupt)) void isr_ud  (void *f) {
    u64 *hw = (u64*)f;
    if ((hw[1] & 3) == 3 && g_ring3_kernel_rsp) fork_child_fault_exit();
    ud_dump_all((u64*)f);
    (void)f; panic("UD");
}
__attribute__((interrupt)) void isr_nm  (void *f) { (void)f; panic("NM"); }
__attribute__((interrupt)) void isr_cso (void *f) { (void)f; panic("CSO"); }
__attribute__((interrupt)) void isr_mf  (void *f) { (void)f; panic("MF"); }
__attribute__((interrupt)) void isr_mc  (void *f) { (void)f; panic("MC"); }
__attribute__((interrupt)) void isr_xm  (void *f) { (void)f; panic("XM"); }
__attribute__((interrupt)) void isr_ve  (void *f) { (void)f; panic("VE"); }
__attribute__((interrupt)) void isr_cp  (void *f) { (void)f; panic("CP"); }
__attribute__((interrupt)) void isr_df  (void *f, u64 e) { (void)f; panic_err("DF", e); }
__attribute__((interrupt)) void isr_ts  (void *f, u64 e) { (void)f; panic_err("TS", e); }
__attribute__((interrupt)) void isr_np  (void *f, u64 e) { (void)f; panic_err("NP", e); }
__attribute__((interrupt)) void isr_ss  (void *f, u64 e) { (void)f; panic_err("SS", e); }
__attribute__((interrupt)) void isr_ac  (void *f, u64 e) { (void)f; panic_err("AC", e); }
__attribute__((interrupt)) void isr_vc  (void *f, u64 e) { (void)f; panic_err("VC", e); }
__attribute__((interrupt)) void isr_sx  (void *f, u64 e) { (void)f; panic_err("SX", e); }
__attribute__((interrupt)) void isr_gp (void *f, u64 e) {
    u64 *hw = (u64*)f;
    if ((hw[1] & 3) == 3 && g_ring3_kernel_rsp) {
        ser_puts("UGP RIP="); ser_hex(hw[0]);
        ser_puts(" ERR="); ser_hex(e);
        ser_puts(" (user killed)\n");
        fork_child_fault_exit();
        ring3_exit_asm();
    }
    { extern void ser_puts(const char *); extern void ser_hex(u64); extern void ser_putc(char);
      ser_puts("GP RIP="); ser_hex(hw[0]); ser_puts(" CS="); ser_hex(hw[1] & 0xFFFF);
      ser_puts(" RFL="); ser_hex(hw[2]); ser_puts(" RSP="); ser_hex(hw[3]); ser_puts(" SS="); ser_hex(hw[4] & 0xFFFF);
      ser_puts(" ERR="); ser_hex(e); ser_putc('\n');
      ser_puts("IRETQ_FRAME RIP="); ser_hex(hw[3] == 0 ? 0 : *(u64*)hw[3]);
      ser_puts(" CS="); ser_hex(hw[3] == 0 ? 0 : ((*(u64*)(hw[3]+8)) & 0xFFFF));
      ser_puts(" RFL="); ser_hex(hw[3] == 0 ? 0 : *(u64*)(hw[3]+16));
      ser_puts(" RSP="); ser_hex(hw[3] == 0 ? 0 : *(u64*)(hw[3]+24));
      ser_puts(" SS="); ser_hex(hw[3] == 0 ? 0 : ((*(u64*)(hw[3]+32)) & 0xFFFF)); ser_putc('\n');
      extern volatile u64 tick;
      ser_puts("TICK="); ser_hex(tick); ser_putc('\n');
      ser_puts("FRAME10:");
      for (int i = -2; i < 6; i++) { ser_putc(' '); ser_hex(*(u64*)(hw[3] + i*8)); }
      ser_putc('\n');
      extern task_t *current;
      extern task_t *ready_head;
      ser_puts("CUR="); ser_hex((u64)current);
      ser_puts(" HEAD="); ser_hex((u64)ready_head); ser_putc('\n');
      if (ready_head) {
          task_t *t = ready_head;
          for (int i = 0; i < 4 && t; i++) {
              if ((u64)t < 0x80000ULL || (u64)t > 0x1000000ULL) { ser_puts("BADT\n"); break; }
              ser_puts("T[");
              ser_dec(t->pid); ser_puts("] st="); ser_dec(t->state);
              ser_puts(" rsp="); ser_hex(t->rsp);
              ser_puts(" next="); ser_hex((u64)t->next); ser_putc('\n');
              if (t->next == ready_head) break;
              t = t->next;
          }
      }
      ser_puts("STACK24:");
      for (int i = 0; i < 24; i++) { ser_putc(' '); ser_hex(*(u64*)((u64)(u64*)0x81F30 + i*8)); }
      ser_putc('\n');
      ser_puts("T2STK:");
      for (int i = 0; i < 128; i++) { ser_putc(' '); ser_hex(*(u64*)((u64)(u64*)0x84000 + i*8)); }
      ser_putc('\n'); }
    (void)f; panic_err("GP", e);
}
__attribute__((interrupt)) void isr_pf (void *f, u64 e) {
    u64 *hw = (u64*)f;
    if ((hw[1] & 3) == 3 && g_ring3_kernel_rsp) {
        u64 cr2;
        __asm__ volatile("mov %%cr2, %0" : "=r"(cr2));
        if (user_demand_fault(cr2)) return;
        ser_puts("UPF RIP="); ser_hex(hw[0]);
        ser_puts(" ERR="); ser_hex(e);
        ser_puts(" CR2="); ser_hex(cr2);
        ser_puts(" (user killed)\n");
        ser_puts("UPF->K\n");
        fork_child_fault_exit();
        ring3_exit_asm();
    }
    ud_dump_all((u64*)f);
    (void)f; panic_err("PF", e);
}
__attribute__((interrupt)) void isr_hv (void *f) { (void)f; panic("HV (idiot)"); }

volatile u64 tick = 0;
volatile u64 preempt_log[12][4] = {0};
volatile u64 text_watch[8][8] = {0};
volatile u64 text_watch_latch[2] = {0};
volatile u64 text_watch_lastgood[5] = {0};
volatile u64 resume_log[32][5] = {0};
volatile u64 resume_idx = 0;

void resume_trace(u64 t, u64 rip, u64 rsp, u64 flag, u64 faddr) __attribute__((used));
void resume_trace(u64 t, u64 rip, u64 rsp, u64 flag, u64 faddr) {
    u64 i = (resume_idx++) & 31;
    resume_log[i][0] = t;
    resume_log[i][1] = rip;
    resume_log[i][2] = rsp;
    resume_log[i][3] = flag;
    resume_log[i][4] = faddr;
}

void restore_bad_trace(void) __attribute__((used));
void restore_bad_trace(void) { ser_puts("RBAD\n"); }
void watch_tick(void) __attribute__((used));
void watch_tick(void) {
    { extern void wd_tick(void); wd_tick(); }
    extern volatile u64 tick;
    u64 t = tick;
    int idx = (int)((t - 1) & 7);
    text_watch[idx][0] = t;
    u64 tyb = (u64)(u64*)task_yield;
    for (int j = 1; j < 8; j++)
        text_watch[idx][j] = *(volatile u64*)(tyb + 8 + (j - 1) * 8);
    if (!text_watch_latch[0]) {
        if (*(volatile u8*)(tyb + 0x23) != 0xC7) {
            text_watch_latch[0] = t;
            text_watch_latch[1] = (u64)current;
            for (int j = 0; j < 5; j++)
                text_watch_lastgood[j] = *(volatile u64*)(tyb + j * 8);
        }
    }
}

u64 isr_get_tick(void) __attribute__((used));
u64 isr_get_tick(void) { return tick; }

void timer_trace(u64 t, u64 irip, u64 saved, u64 frsp) __attribute__((used));
void timer_trace(u64 t, u64 irip, u64 saved, u64 frsp) {
    (void)t; (void)irip; (void)saved; (void)frsp;
    return;
}

static volatile int got_key __attribute__((unused));

extern void isr_syscall_entry(void);

u64 g_ring3_kernel_rsp;

/* Validate (and demand-map) [addr, addr+len) as user-accessible. */
static int user_ok(u64 a, u64 n) {
    return user_check_range(a, n);
}

static int user_strcpy(char *dst, u64 uaddr, u64 max) {
    for (u64 i = 0; i < max; i++) {
        if (!user_ok(uaddr + i, 1)) return -1;
        char c = *(char*)(uaddr + i);
        dst[i] = c;
        if (!c) return (int)i;
    }
    return -1;
}

#define UFDS 8
#define FD_FILE   0
#define FD_PIPE_R 1
#define FD_PIPE_W 2
#define FD_SOCK   3

/* Open-file object shared across fork (POSIX: inherited fds share
 * the same file description and offset).  fd entries point at
 * ufile_t objects with a refcount. */
typedef struct {
    char name[64];
    u32 off;
    u8 type;
    u8 pipe;
    int refcount;
    int used;
} ufile_t;

typedef struct {
    ufile_t *f;
    u8 used;
} ufd_ent_t;

static ufile_t ufile_pool[16];
static int sock_in_use;   /* kernel TCP is single-connection (v1) */
static ufd_ent_t fd_pool[USER_PROC_MAX][UFDS];
static ufd_ent_t *ufds = fd_pool[0]; /* active process fd table */

static ufile_t *ufile_alloc(void) {
    for (int i = 0; i < 16; i++) {
        if (!ufile_pool[i].used) {
            ufile_t *f = &ufile_pool[i];
            f->name[0] = 0;
            f->off = 0;
            f->type = FD_FILE;
            f->pipe = 0;
            f->refcount = 1;
            f->used = 1;
            return f;
        }
    }
    return 0;
}

static void ufile_release(ufile_t *f) {
    if (!f) return;
    if (--f->refcount > 0) return;
    if (f->type == FD_PIPE_R) ipc_pipe_close(f->pipe, 0);
    else if (f->type == FD_PIPE_W) ipc_pipe_close(f->pipe, 1);
    else if (f->type == FD_SOCK) { tcp_close(); sock_in_use = 0; }
    f->used = 0;
    f->refcount = 0;
}

static void fds_release_all(ufd_ent_t *tab) {
    for (int i = 0; i < UFDS; i++) {
        if (tab[i].used) {
            ufile_release(tab[i].f);
            tab[i].f = 0;
            tab[i].used = 0;
        }
    }
}

/* Nested coroutine fork: per-process tree state lives in
 * mm_proc_t (parent/first_child/active_child/saved_frame/zombie).
 * Only the leaf of the active path runs; each ancestor is
 * suspended in its saved_frame with active_child pointing down
 * the path.  Exited children stay as zombie skeletons (address
 * space already disposed) until wait() reaps their slot. */
static void load_cr3(u64 pml4) {
    __asm__ volatile("movq %0, %%cr3" :: "r"(pml4) : "memory");
}

#define FORK_FAULT_STATUS 139  /* 128 + 11 (SIGSEGV-style), our convention */

static syscall_frame_t fork_resume_buf;

static mm_proc_t *fork_root_of(mm_proc_t *p) {
    while (p && p->parent) p = p->parent;
    return p;
}

static void fork_link_child(mm_proc_t *parent, mm_proc_t *child) {
    child->parent = parent;
    child->next_sibling = parent->first_child;
    parent->first_child = child;
}

static void fork_unlink(mm_proc_t *x) {
    mm_proc_t *p = x->parent;
    if (!p) return;
    if (p->first_child == x) {
        p->first_child = x->next_sibling;
    } else {
        mm_proc_t *s = p->first_child;
        while (s && s->next_sibling != x) s = s->next_sibling;
        if (s) s->next_sibling = x->next_sibling;
    }
    x->next_sibling = 0;
}

/* Finish exiting process x (parent must exist): release its fds,
 * dispose its address space, leave a zombie skeleton linked under
 * the parent, reparent x's own zombie children to the grandparent
 * (POSIX orphan adoption, simplified to the grandparent), clear
 * the parent's active/suspended state and prepare the resume
 * frame (parent saved_frame copy with rax = x pid).  Returns the
 * parent to resume. */
static mm_proc_t *fork_finish_proc(mm_proc_t *x, int status) {
    mm_proc_t *p = x->parent;
    int xslot = user_proc_slot(x);
    fds_release_all(fd_pool[xslot]);
    user_proc_dispose_addr(x);
    x->is_zombie = 1;
    x->exit_status = status;
    if (p) {
        mm_proc_t *orph = x->first_child;
        while (orph) {
            mm_proc_t *nxt = orph->next_sibling;
            orph->parent = p;
            orph->next_sibling = p->first_child;
            p->first_child = orph;
            orph = nxt;
        }
        x->first_child = 0;
        p->active_child = 0;
        fork_resume_buf = p->saved_frame;
        fork_resume_buf.rax = (u64)(xslot + 1); /* child pid */
    }
    return p;
}

/* Child fault (PF/GP/UD) at any depth: finish the faulting proc
 * with FORK_FAULT_STATUS and resume its suspended parent instead
 * of abandoning the tree.  Returns only when the fault did not
 * come from a process with a parent. */
static void fork_child_fault_exit(void) {
    mm_proc_t *x = user_current;
    if (!x || !x->parent) return;
    mm_proc_t *p = fork_finish_proc(x, FORK_FAULT_STATUS);
    user_current = p;
    ufds = fd_pool[user_proc_slot(p)];
    paging_set_user_pml4(p->pml4_phys);
    load_cr3(p->pml4_phys);
    fork_resume_asm(&fork_resume_buf);
}

/* Dispose the fork tree under p (post-order: children first);
 * the root slot itself is kept for reuse by exec3 reset. */
static void fork_dispose_tree(mm_proc_t *p, int is_root) {
    mm_proc_t *c = p->first_child;
    while (c) {
        mm_proc_t *nxt = c->next_sibling;
        fork_dispose_tree(c, 0);
        c = nxt;
    }
    p->first_child = 0;
    p->active_child = 0;
    fds_release_all(fd_pool[user_proc_slot(p)]);
    user_proc_dispose_addr(p);
    if (!is_root) user_proc_free_slot(p);
    p->is_zombie = 0;
    p->parent = 0;
    p->next_sibling = 0;
}

/* Safety net for exits that bypass fork_child_fault_exit (rare):
 * tear down the whole tree of the current process before the
 * next program load. */
void fork_abandon_cleanup(void) {
    if (!user_current) return;
    mm_proc_t *root = fork_root_of(user_current);
    fork_dispose_tree(root, 1);
    user_current = root;
    ufds = fd_pool[user_proc_slot(root)];
    paging_set_user_pml4(paging_pml4_phys());
}

static int ufd_get(u64 fd) {
    if (fd < 3 || fd >= 3 + UFDS) return -1;
    int i = (int)(fd - 3);
    return ufds[i].used ? i : -1;
}

/* Socket send/recv helpers over the kernel's single TCP
 * connection.  send: loop tcp_send in 256B chunks from user
 * memory.  recv: loop tcp_recv until len filled, short read,
 * timeout, or error.  Return byte count or -1. */
static int sock_send_user(u64 buf, u64 len) {
    u64 total = 0;
    while (total < len) {
        u32 chunk = (len - total > 256) ? 256 : (u32)(len - total);
        u8 kb[256];
        if (!user_ok(buf + total, chunk))
            return total ? (int)total : -1;
        for (u32 j = 0; j < chunk; j++) kb[j] = ((u8 *)(unsigned long long)buf)[total + j];
        if (tcp_send(kb, chunk) != 0)
            return total ? (int)total : -1;
        total += chunk;
    }
    return (int)total;
}

static int sock_recv_user(u64 buf, u64 len, u32 timeout_ticks) {
    u64 total = 0;
    while (total < len) {
        u32 chunk = (len - total > 256) ? 256 : (u32)(len - total);
        u8 kb[256];
        int r;
        if (!user_ok(buf + total, chunk)) return -1;
        r = tcp_recv(kb, chunk, timeout_ticks);
        if (r < 0) return total ? (int)total : -1;
        if (r == 0) break;
        for (int j = 0; j < r; j++)
            ((u8 *)(unsigned long long)buf)[total + j] = kb[j];
        total += (u64)r;
        if ((u32)r < chunk) break;
    }
    return (int)total;
}

/* Called before loading a new ring3 program: drop its fd table and all
 * IPC objects so a crashed app cannot leak pipes/queues/segments. */
void user_fds_reset(void) {
    fds_release_all(ufds);
    ipc_reset();
}

void isr_syscall_c(syscall_frame_t *frame) __attribute__((used));
void isr_syscall_c(syscall_frame_t *frame) {
    if (frame->rax < 10) {
        char _sb[3]; _sb[0]='S'; _sb[1]=(char)('0'+(char)frame->rax); _sb[2]=0;
        extern void net_telem(const char *s); net_telem(_sb);
    }
    switch (frame->rax) {
        case SYS_EXIT: {
            int code = (int)frame->rdi;
            if (user_current && user_current->parent) {
                mm_proc_t *x = user_current;
                mm_proc_t *p = fork_finish_proc(x, code);
                user_current = p;
                ufds = fd_pool[user_proc_slot(p)];
                paging_set_user_pml4(p->pml4_phys);
                load_cr3(p->pml4_phys);
                *frame = fork_resume_buf;
                break; /* normal return resumes the parent */
            }
            if (g_ring3_kernel_rsp) ring3_exit_asm();
            arch_cli_hlt();
            break;
        }
        case SYS_WRITE: {
            u64 fd = frame->rdi, buf = frame->rsi, len = frame->rdx;
            if (len > 4096) len = 4096;
            if (fd == 1 || fd == 2) {
                if (!user_ok(buf, len)) { frame->rax = (u64)-1; break; }
                for (u64 i = 0; i < len; i++) ser_putc(((char*)buf)[i]);
                frame->rax = len;
            } else {
                int i = ufd_get(fd);
                if (i < 0) { frame->rax = (u64)-1; break; }
                if (ufds[i].f->type == FD_SOCK) {
                    int r = sock_send_user(buf, len);
                    frame->rax = (r < 0) ? (u64)-1 : (u64)r;
                    break;
                }
                if (len > 256) len = 256;
                if (!user_ok(buf, len)) { frame->rax = (u64)-1; break; }
                if (ufds[i].f->type == FD_PIPE_W) {
                    u8 kb[256];
                    for (u64 j = 0; j < len; j++) kb[j] = ((u8*)buf)[j];
                    int r = ipc_pipe_write(ufds[i].f->pipe, kb, (u32)len);
                    frame->rax = (r < 0) ? (u64)-1 : (u64)r;
                    break;
                }
                if (ufds[i].f->type != FD_FILE) { frame->rax = (u64)-1; break; }
                u8 kb[256];
                for (u64 j = 0; j < len; j++) kb[j] = ((u8*)buf)[j];
                int r = vfs_write(ufds[i].f->name, kb, ufds[i].f->off, (u32)len);
                if (r < 0) { frame->rax = (u64)-1; break; }
                ufds[i].f->off += (u32)r;
                frame->rax = (u64)r;
            }
            break;
        }
        case SYS_READ: {
            u64 fd = frame->rdi, buf = frame->rsi, len = frame->rdx;
            if (len == 0) { frame->rax = 0; break; }
            if (!user_ok(buf, len > 256 ? 256 : len)) { frame->rax = (u64)-1; break; }
            if (fd == 0) {
                u64 n = 0;
                while (n < len && n < 256 && keyboard_hasc()) {
                    ((char*)buf)[n++] = keyboard_getc();
                }
                frame->rax = n;
            } else {
                int i = ufd_get(fd);
                if (i < 0) { frame->rax = (u64)-1; break; }
                if (ufds[i].f->type == FD_SOCK) {
                    int r = sock_recv_user(buf, len, 500);
                    frame->rax = (r < 0) ? (u64)-1 : (u64)r;
                    break;
                }
                if (len > 256) len = 256;
                if (ufds[i].f->type == FD_PIPE_R) {
                    int r = ipc_pipe_read(ufds[i].f->pipe, (u8*)buf, (u32)len);
                    frame->rax = (r < 0) ? (u64)-1 : (u64)r;
                    break;
                }
                if (ufds[i].f->type != FD_FILE) { frame->rax = (u64)-1; break; }
                int r = vfs_read(ufds[i].f->name, (u8*)buf, ufds[i].f->off, (u32)len);
                if (r < 0) { frame->rax = (u64)-1; break; }
                ufds[i].f->off += (u32)r;
                frame->rax = (u64)r;
            }
            break;
        }
        case SYS_OPEN: {
            char path[64];
            if (user_strcpy(path, frame->rdi, 63) < 0) { frame->rax = (u64)-1; break; }
            if (vfs_is_dir(path)) { frame->rax = (u64)-1; break; }
            if (!vfs_exists(path)) {
                if (!(frame->rsi & SYS_OPEN_CREAT)) { frame->rax = (u64)-1; break; }
                if (vfs_create(path, 0) != 0) { frame->rax = (u64)-1; break; }
            }
            int slot = -1;
            for (int i = 0; i < UFDS; i++) if (!ufds[i].used) { slot = i; break; }
            if (slot < 0) { frame->rax = (u64)-1; break; }
            ufile_t *f = ufile_alloc();
            if (!f) { frame->rax = (u64)-1; break; }
            int k = 0;
            for (; path[k] && k < 63; k++) f->name[k] = path[k];
            f->name[k] = 0;
            f->off = 0;
            f->type = FD_FILE;
            f->pipe = 0;
            ufds[slot].f = f;
            ufds[slot].used = 1;
            frame->rax = (u64)(slot + 3);
            break;
        }
        case SYS_CLOSE: {
            int i = ufd_get(frame->rdi);
            if (i < 0) { frame->rax = (u64)-1; break; }
            ufile_release(ufds[i].f);
            ufds[i].f = 0;
            ufds[i].used = 0;
            frame->rax = 0;
            break;
        }
        case SYS_SEEK: {
            int i = ufd_get(frame->rdi);
            if (i < 0) { frame->rax = (u64)-1; break; }
            if (ufds[i].f->type != FD_FILE) { frame->rax = (u64)-1; break; }
            long long off = (long long)frame->rsi;
            long long base = 0;
            if (frame->rdx == 1) base = (long long)ufds[i].f->off;
            else if (frame->rdx == 2) base = (long long)vfs_size(ufds[i].f->name);
            long long n = base + off;
            if (n < 0) { frame->rax = (u64)-1; break; }
            ufds[i].f->off = (u32)n;
            frame->rax = (u64)n;
            break;
        }
        case SYS_TRUNCATE: {
            int i = ufd_get(frame->rdi);
            if (i < 0 || ufds[i].f->type != FD_FILE) { frame->rax = (u64)-1; break; }
            frame->rax = (vfs_truncate(ufds[i].f->name, (u32)frame->rsi) == 0)
                             ? 0 : (u64)-1;
            break;
        }
        case SYS_SOCKET: {
            int slot = -1;
            if (sock_in_use) { frame->rax = (u64)-1; break; }
            for (int i = 0; i < UFDS; i++) if (!ufds[i].used) { slot = i; break; }
            if (slot < 0) { frame->rax = (u64)-1; break; }
            {
                ufile_t *f = ufile_alloc();
                if (!f) { frame->rax = (u64)-1; break; }
                f->type = FD_SOCK;
                f->pipe = 0;
                ufds[slot].f = f;
                ufds[slot].used = 1;
                sock_in_use = 1;
                frame->rax = (u64)(slot + 3);
            }
            break;
        }
        case SYS_CONNECT: {
            int i = ufd_get(frame->rdi);
            if (i < 0 || ufds[i].f->type != FD_SOCK) { frame->rax = (u64)-1; break; }
            frame->rax = (tcp_connect((u32)frame->rsi, (u16)frame->rdx) == 0)
                             ? 0 : (u64)-1;
            break;
        }
        case SYS_SEND: {
            int i = ufd_get(frame->rdi);
            if (i < 0 || ufds[i].f->type != FD_SOCK) { frame->rax = (u64)-1; break; }
            {
                int r = sock_send_user(frame->rsi, frame->rdx);
                frame->rax = (r < 0) ? (u64)-1 : (u64)r;
            }
            break;
        }
        case SYS_RECV: {
            int i = ufd_get(frame->rdi);
            if (i < 0 || ufds[i].f->type != FD_SOCK) { frame->rax = (u64)-1; break; }
            {
                u32 to = frame->rcx ? (u32)frame->rcx : 500;
                int r = sock_recv_user(frame->rsi, frame->rdx, to);
                frame->rax = (r < 0) ? (u64)-1 : (u64)r;
            }
            break;
        }
        case SYS_DNS: {
            char name[128];
            u32 ip = 0;
            if (user_strcpy(name, frame->rdi, 127) < 0) { frame->rax = (u64)-1; break; }
            if (!frame->rsi || !user_ok(frame->rsi, 4)) { frame->rax = (u64)-1; break; }
            if (dns_resolve(name, net_dns_server(), &ip, 300) != 0) {
                frame->rax = (u64)-1;
                break;
            }
            *(u32 *)(unsigned long long)frame->rsi = ip;
            frame->rax = 0;
            break;
        }
        case SYS_SLEEP: {
            u64 dt = (frame->rdi + 9) / 10;
            u64 t0 = tick;
            while (tick - t0 < dt) arch_sti_hlt();
            frame->rax = 0;
            break;
        }
        case SYS_GETKEY: {
            /* Truly non-blocking: -1 until a complete key decodes
             * (break/prefix bytes are consumed silently). */
            int kc = keyboard_try_getc();
            frame->rax = (kc >= 0) ? (u64)(u8)kc : (u64)-1;
            break;
        }
        case SYS_GETPID:
            frame->rax = (u64)(user_proc_slot(user_current) + 1);
            break;
        case SYS_FORK: {
            mm_proc_t *me = user_current;
            /* The running leaf never has an active child (it would
             * be suspended); reject defensively.  Nested forks are
             * fine: the child itself may fork again. */
            if (me->active_child) { frame->rax = (u64)-1; break; }
            mm_proc_t *child = user_proc_clone(me);
            if (!child) { frame->rax = (u64)-1; break; }
            int cslot = user_proc_slot(child);
            int pslot = user_proc_slot(me);
            if (cslot < 0 || pslot < 0) {
                user_proc_dispose(child);
                frame->rax = (u64)-1;
                break;
            }
            for (int i = 0; i < UFDS; i++) {
                fd_pool[cslot][i] = fd_pool[pslot][i];
                if (fd_pool[cslot][i].used && fd_pool[cslot][i].f)
                    fd_pool[cslot][i].f->refcount++;
            }
            me->saved_frame = *frame;
            me->active_child = child;
            fork_link_child(me, child);
            user_current = child;
            ufds = fd_pool[cslot];
            paging_set_user_pml4(child->pml4_phys);
            load_cr3(child->pml4_phys);
            frame->rax = 0; /* child sees fork() == 0 */
            break;
        }
        case SYS_WAIT: {
            /* rdi = pid to reap (0 = any zombie), rsi = status out
             * (nullable).  Returns reaped pid or -1 (none ready).
             * Non-blocking: callers poll (no SIGCHLD model yet). */
            mm_proc_t *me = user_current;
            u64 want = frame->rdi;
            mm_proc_t *z = 0;
            if (frame->rsi && !user_ok(frame->rsi, 4)) {
                frame->rax = (u64)-1;
                break;
            }
            for (mm_proc_t *c = me->first_child; c; c = c->next_sibling) {
                if (!c->is_zombie) continue;
                if (want && (u64)(user_proc_slot(c) + 1) != want) continue;
                z = c;
                break;
            }
            if (!z) { frame->rax = (u64)-1; break; }
            {
                int st = z->exit_status;
                int zid = user_proc_slot(z) + 1;
                fork_unlink(z);
                user_proc_free_slot(z);
                if (frame->rsi) *(int *)(unsigned long long)frame->rsi = st;
                frame->rax = (u64)zid;
            }
            break;
        }
        case SYS_EXECVE: {
            extern int elf_load_user(const char *path, u64 *entry, u64 *stack);
            char path[128];
            if (user_strcpy(path, frame->rdi, sizeof(path)) < 0) {
                frame->rax = (u64)-1;
                break;
            }
            /* Copy argv[] strings out of the old address space now
             * (their pointers die with the PML4 switch below). */
            char kargv_store[16][128];
            const char *kargv[16];
            int kargc = 0;
            if (frame->rsi) {
                u64 *uargv = (u64 *)(unsigned long long)frame->rsi;
                for (int i = 0; i < 16; i++) {
                    u64 up = 0;
                    if (!user_ok((u64)&uargv[i], 8)) break;
                    up = uargv[i];
                    if (!up) break;
                    if (user_strcpy(kargv_store[i], up, 127) < 0) break;
                    kargv[kargc++] = kargv_store[i];
                }
            }
            if (kargc == 0) { kargv_store[0][0] = 0; kargv[0] = kargv_store[0]; kargc = 1; }
            u64 old_pml4 = user_current->pml4_phys;
            u64 np = paging_user_pml4_new();
            if (!np) { frame->rax = (u64)-1; break; }
            paging_set_user_pml4(np);
            u64 entry = 0, stack = 0;
            if (elf_load_user(path, &entry, &stack) < 0) {
                paging_user_pml4_free(np);
                paging_set_user_pml4(old_pml4);
                frame->rax = (u64)-1;
                break;
            }
            /* success: lay out argc/argv on the new stack */
            {
                extern int user_setup_argv(u64, int, const char **, u64 *);
                u64 nrsp = stack;
                if (user_setup_argv(stack + 16, kargc, kargv, &nrsp) == 0)
                    stack = nrsp;
            }
            /* discard the old image (unmap its shm first) */
            paging_set_user_pml4(old_pml4);
            for (int i = 0; i < USER_MMAP_MAX; i++) {
                if (!user_current->regions[i].used || !user_current->regions[i].shm)
                    continue;
                for (u64 va = user_current->regions[i].start;
                     va < user_current->regions[i].end; va += 0x1000)
                    (void)paging_unmap_page(va);
            }
            if (user_current->own_pml4) paging_user_pml4_free(old_pml4);
            user_current->pml4_phys = np;
            user_current->own_pml4 = 1;
            for (int i = 0; i < USER_MMAP_MAX; i++) {
                user_current->regions[i].used = 0;
                user_current->regions[i].shm = 0;
            }
            user_current->mmap_next = USER_MMAP_BASE;
            user_current->brk = USER_HEAP_BASE;
            paging_set_user_pml4(np);
            load_cr3(np);
            frame->rip = entry;
            frame->user_rsp = stack;
            frame->rax = 0; frame->rcx = 0; frame->rdx = 0; frame->rbx = 0;
            frame->rbp = 0; frame->rsi = 0; frame->rdi = 0;
            frame->r8 = 0; frame->r9 = 0; frame->r10 = 0; frame->r11 = 0;
            frame->r12 = 0; frame->r13 = 0; frame->r14 = 0; frame->r15 = 0;
            break; /* iret enters the new image; never returns here */
        }
        case SYS_GET_TICK:
            frame->rax = tick;
            break;
        case SYS_BRK: {
            u64 req = frame->rdi;
            if (req < USER_HEAP_BASE || req > USER_HEAP_LIMIT) {
                frame->rax = (u64)-1;
                break;
            }
            user_brk_cur = req;
            frame->rax = user_brk_cur;
            break;
        }
        case SYS_MMAP: {
            u64 addr = frame->rdi, len = frame->rsi, prot = frame->rdx;
            frame->rax = user_mmap(addr, len, prot);
            break;
        }
        case SYS_MUNMAP: {
            frame->rax = (u64)user_munmap(frame->rdi, frame->rsi);
            break;
        }
        case SYS_PIPE: {
            u64 uptr = frame->rdi;
            if (!user_ok(uptr, 8)) { frame->rax = (u64)-1; break; }
            int sr = -1, sw = -1;
            for (int i = 0; i < UFDS; i++) {
                if (ufds[i].used) continue;
                if (sr < 0) sr = i;
                else { sw = i; break; }
            }
            if (sr < 0 || sw < 0) { frame->rax = (u64)-1; break; }
            int id = ipc_pipe_create();
            if (id < 0) { frame->rax = (u64)-1; break; }
            ufile_t *fr = ufile_alloc();
            ufile_t *fw = fr ? ufile_alloc() : 0;
            if (!fr || !fw) {
                if (fr) ufile_release(fr);
                frame->rax = (u64)-1;
                break;
            }
            fr->type = FD_PIPE_R;
            fr->pipe = (u8)id;
            fw->type = FD_PIPE_W;
            fw->pipe = (u8)id;
            ufds[sr].f = fr;
            ufds[sr].used = 1;
            ufds[sw].f = fw;
            ufds[sw].used = 1;
            ((u32*)(unsigned long long)uptr)[0] = (u32)(sr + 3);
            ((u32*)(unsigned long long)uptr)[1] = (u32)(sw + 3);
            frame->rax = 0;
            break;
        }
        case SYS_MQ_CREATE:
            frame->rax = (u64)ipc_mq_create();
            break;
        case SYS_MQ_SEND: {
            u64 id = frame->rdi, buf = frame->rsi, len = frame->rdx;
            if (len > IPC_MQ_MSG_SIZE || (len && !user_ok(buf, len))) {
                frame->rax = (u64)-1;
                break;
            }
            u8 tmp[IPC_MQ_MSG_SIZE];
            for (u64 i = 0; i < len; i++) tmp[i] = ((u8*)buf)[i];
            frame->rax = (u64)ipc_mq_send((int)id, tmp, (u32)len);
            break;
        }
        case SYS_MQ_RECV: {
            u64 id = frame->rdi, buf = frame->rsi, len = frame->rdx;
            if (len > IPC_MQ_MSG_SIZE) len = IPC_MQ_MSG_SIZE;
            if (len && !user_ok(buf, len)) { frame->rax = (u64)-1; break; }
            u8 tmp[IPC_MQ_MSG_SIZE];
            int r = ipc_mq_recv((int)id, tmp, (u32)len);
            if (r < 0) { frame->rax = (u64)-1; break; }
            u64 n = (u64)r < len ? (u64)r : len;
            for (u64 i = 0; i < n; i++) ((u8*)buf)[i] = tmp[i];
            frame->rax = (u64)r;
            break;
        }
        case SYS_MQ_DESTROY:
            ipc_mq_destroy((int)frame->rdi);
            frame->rax = 0;
            break;
        case SYS_SHMGET:
            frame->rax = (u64)ipc_shm_create((u32)frame->rdi);
            break;
        case SYS_SHMAT:
            frame->rax = user_shmat((int)frame->rdi);
            break;
        case SYS_SHMDT:
            frame->rax = (u64)user_shmdt(frame->rdi);
            break;
        case SYS_SHMCTL:
            ipc_shm_destroy((int)frame->rdi);
            frame->rax = 0;
            break;
        default:
            frame->rax = (u64)-1;
            break;
    }
}

__attribute__((interrupt)) void isr_spurious(void *f) {
    (void)f;
}

__attribute__((interrupt)) void isr_keyboard(void *f) {
    (void)f;
    u8 sc = inb(0x60);
    keyboard_isr(sc);
    entropy_add((u32)tick ^ ((u32)sc << 8));   /* human timing jitter */
    irq_eoi(1);
}
__attribute__((interrupt)) void isr_mouse(void *f) {
    (void)f;
    u8 data = inb(0x60);
    mouse_isr(data);
    irq_eoi(12);
}
extern void isr_timer_preempt(void);
#include "task.h"
void isr_init(void) __attribute__((used));
void isr_init(void) {
    got_key = 0;
    idt_set(0,  (u64)isr_div,  0xE, 0);
    idt_set(1,  (u64)isr_debug,0xE, 0);
    idt_set(2,  (u64)isr_nmi,  0xE, 0);
    idt_set(3,  (u64)isr_bp,   0xE, 3);
    idt_set(4,  (u64)isr_of,   0xE, 3);
    idt_set(5,  (u64)isr_br,   0xE, 0);
    idt_set(6,  (u64)isr_ud,   0xE, 0);
    idt_set(7,  (u64)isr_nm,   0xE, 0);
    idt_set(8,  (u64)isr_df,   0xE, 0);
    idt_set(9,  (u64)isr_cso,  0xE, 0);
    idt_set(10, (u64)isr_ts,   0xE, 0);
    idt_set(11, (u64)isr_np,   0xE, 0);
    idt_set(12, (u64)isr_ss,   0xE, 0);
    idt_set(13, (u64)isr_gp,   0xE, 0);
    idt_set(14, (u64)isr_pf,   0xE, 0);
    idt_set(16, (u64)isr_mf,   0xE, 0);
    idt_set(17, (u64)isr_ac,   0xE, 0);
    idt_set(18, (u64)isr_mc,   0xE, 0);
    idt_set(19, (u64)isr_xm,   0xE, 0);
    idt_set(20, (u64)isr_ve,   0xE, 0);
    idt_set(21, (u64)isr_cp,   0xE, 0);
    idt_set(28, (u64)isr_hv,   0xE, 0);
    idt_set(29, (u64)isr_vc,   0xE, 0);
    idt_set(30, (u64)isr_sx,   0xE, 0);

    idt_set(32, (u64)isr_timer_preempt, 0xE, 0);
    idt_set(33, (u64)isr_keyboard, 0xE, 0);
    idt_set(44, (u64)isr_mouse, 0xE, 0);
    idt_set(0x80, (u64)isr_syscall_entry, 0xE, 3);
    idt_set(0xFF, (u64)isr_spurious, 0xE, 0);
}
