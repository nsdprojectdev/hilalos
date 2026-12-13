#include "pic.h"
#include "io.h"
#include "apic.h"

#define PIC1_CMD  0x20
#define PIC1_DATA 0x21
#define PIC2_CMD  0xA0
#define PIC2_DATA 0xA1

#define ICW1_ICW4   0x01
#define ICW1_INIT   0x10
#define ICW4_8086   0x01

#define PIT_CH0     0x40
#define PIT_CMD     0x43

static u16 pic_mask_val = 0xFFFF;

void pic_init(void) {
    u8 m1 = pic_mask_val & 0xFF;
    u8 m2 = (pic_mask_val >> 8) & 0xFF;

    outb(PIC1_CMD,  ICW1_INIT | ICW1_ICW4);
    outb(PIC2_CMD,  ICW1_INIT | ICW1_ICW4);
    outb(PIC1_DATA, 0x20);
    outb(PIC2_DATA, 0x28);
    outb(PIC1_DATA, 4);
    outb(PIC2_DATA, 2);
    outb(PIC1_DATA, ICW4_8086);
    outb(PIC2_DATA, ICW4_8086);
    outb(PIC1_DATA, m1);
    outb(PIC2_DATA, m2);

    u32 div = 1193182 / 100;
    outb(PIT_CMD, 0x36);
    outb(PIT_CH0, div & 0xFF);
    outb(PIT_CH0, (div >> 8) & 0xFF);
}

void pic_eoi(int irq) {
    if (irq >= 8) outb(PIC2_CMD, 0x20);
    outb(PIC1_CMD, 0x20);
}

void pic_mask_all(void) {
    pic_mask_val = 0xFFFF;
    outb(PIC1_DATA, 0xFF);
    outb(PIC2_DATA, 0xFF);
}

void pic_unmask(int irq) {
    if (apic_is_enabled()) return;
    pic_mask_val &= ~(1 << irq);
    if (irq < 8)
        outb(PIC1_DATA, pic_mask_val & 0xFF);
    else
        outb(PIC2_DATA, (pic_mask_val >> 8) & 0xFF);
}

void pic_mask(int irq) {
    if (apic_is_enabled()) return;
    pic_mask_val |= (1 << irq);
    if (irq < 8)
        outb(PIC1_DATA, pic_mask_val & 0xFF);
    else
        outb(PIC2_DATA, (pic_mask_val >> 8) & 0xFF);
}
