#ifndef IDT_H
#define IDT_H

#include "hilalos.h"

void idt_init(void);
void idt_set(int n, u64 handler, u8 type, u8 dpl);

#endif
