#ifndef STRING_H
#define STRING_H

#include "hilalos.h"

int  strcmp(const char *a, const char *b);
int  strncmp(const char *a, const char *b, u32 n);
u32  strlen(const char *s);
char *strcpy(char *dst, const char *src);

#endif
