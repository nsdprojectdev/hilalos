#ifndef _STDIO_H
#define _STDIO_H

#include <stddef.h>
#include <stdarg.h>
#include <sys/types.h>

#define EOF (-1)
#define BUFSIZ 512

typedef struct {
    int fd;
    int eof;
    int err;
    int ungot;
} FILE;

extern FILE *stdin;
extern FILE *stdout;
extern FILE *stderr;

int    printf(const char *fmt, ...);
int    fprintf(FILE *f, const char *fmt, ...);
int    sprintf(char *buf, const char *fmt, ...);
int    snprintf(char *buf, size_t n, const char *fmt, ...);
int    vsnprintf(char *buf, size_t n, const char *fmt, va_list ap);
int    puts(const char *s);
int    putchar(int c);
int    getchar(void);
ssize_t fread(void *ptr, size_t size, size_t nmemb, FILE *f);
ssize_t fwrite(const void *ptr, size_t size, size_t nmemb, FILE *f);
char  *fgets(char *s, int n, FILE *f);
int    fgetc(FILE *f);
int    fputc(int c, FILE *f);
int    fseek(FILE *f, long off, int whence);
long   ftell(FILE *f);
int    feof(FILE *f);
int    ferror(FILE *f);
void   clearerr(FILE *f);
FILE  *fopen(const char *path, const char *mode);
int    fclose(FILE *f);

#endif
