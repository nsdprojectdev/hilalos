#ifndef MOUSE_H
#define MOUSE_H

#include "hilalos.h"

void mouse_isr(u8 data);
int mouse_init(void);
void mouse_get_state(int *x, int *y, int *buttons);
void mouse_usb_input(unsigned char buttons, int dx, int dy);
u64 mouse_irq_count(void);

#endif
