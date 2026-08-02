#ifndef PANIC_H
#define PANIC_H

#include "hilalos.h"

#define panic(msg)    _panic(__FILE__, __LINE__, msg)
#define panic_err(msg, err) _panic_err(__FILE__, __LINE__, msg, err)
#define assert(expr)  do { if (!(expr)) _assert(__FILE__, __LINE__, #expr); } while(0)

void _panic(const char *file, int line, const char *msg);
void _assert(const char *file, int line, const char *expr);
void _panic_err(const char *file, int line, const char *msg, u64 err);

void p_putc(char c);
void p_puts(const char *s);
void p_hex(u64 v);
void p_dec(u64 v);

#endif
