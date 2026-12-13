#ifndef FBCON_H
#define FBCON_H

#include "hilalos.h"

void fbcon_init(u64 addr, int w, int h, int pitch);
void fbcon_putc(char c);
void fbcon_clear(void);

#endif
