#include "isr.h"
#include "idt.h"
#include "io.h"
#include "pic.h"
#include "keyboard.h"
#include "mouse.h"
#include "task.h"
#include "panic.h"
#include "syscall.h"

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
__attribute__((interrupt)) void isr_ud  (void *f) {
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

void watch_tick(void) __attribute__((used));
void watch_tick(void) {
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
    extern void ser_puts(const char *); extern void ser_hex(u64); extern void ser_putc(char);
    ser_puts("TT"); ser_hex(t);
    ser_puts(" irip="); ser_hex(irip);
    ser_puts(" saved="); ser_hex(saved);
    ser_puts(" frsp="); ser_hex(frsp);
    ser_putc('\n');
}

static volatile int got_key __attribute__((unused));

extern void isr_syscall_entry(void);

void isr_syscall_c(syscall_frame_t *frame) __attribute__((used));
void isr_syscall_c(syscall_frame_t *frame) {
    switch (frame->rax) {
        case SYS_EXIT:
            __asm__ volatile("cli; hlt");
            break;
        case SYS_WRITE:
            ser_putc((char)frame->rdi);
            break;
        case SYS_GET_TICK:
            frame->rax = tick;
            break;
        default:
            frame->rax = (u64)-1;
            break;
    }
}

__attribute__((interrupt)) void isr_keyboard(void *f) {
    (void)f;
    u8 sc = inb(0x60);
    keyboard_isr(sc);
    pic_eoi(1);
}
__attribute__((interrupt)) void isr_mouse(void *f) { (void)f; }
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
}
