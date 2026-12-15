#ifndef KEYBOARD_H
#define KEYBOARD_H

#include "hilalos.h"

void keyboard_isr(u8 scancode);
int keyboard_init(void);
int keyboard_hasc(void);
char keyboard_getc(void);
int keyboard_try_getc(void);
void keyboard_stats(u32 *fill, u32 *isr_total, u32 *calls, u32 *caps);

#endif
