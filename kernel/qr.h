#ifndef QR_H
#define QR_H

#include "hilalos.h"

/* Render a QR code (versions 1-3, ECC level L, byte mode) at text cell
   (x0,y0). Each module occupies 1 column; two module rows share one
   character cell via CP437 half blocks (0xDF/0xDC/0xDB).
   Returns the number of character rows used, or 0 on failure. */
int qr_render_vga(int x0, int y0, const u8 *data, int len);

/* debug: build and print the raw module matrix (0/1) via ser_putc */
int qr_debug_dump(const u8 *data, int len);

#endif