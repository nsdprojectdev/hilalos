#ifndef KEYBOARD_H
#define KEYBOARD_H

#include "hilalos.h"

void keyboard_isr(u8 scancode);
int keyboard_init(void);
int keyboard_hasc(void);
char keyboard_getc(void);

#endif
