#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <fcntl.h>

static FILE f_stdin  = { 0, 0, 0, -1 };
static FILE f_stdout = { 1, 0, 0, -1 };
static FILE f_stderr = { 2, 0, 0, -1 };
FILE *stdin  = &f_stdin;
FILE *stdout = &f_stdout;
FILE *stderr = &f_stderr;

typedef struct {
    char *buf;
    size_t cap;
    size_t len;
} out_t;

static void out_ch(out_t *o, char c) {
    if (o->len + 1 < o->cap) o->buf[o->len] = c;
    o->len++;
}

static void out_str(out_t *o, const char *s, size_t n) {
    for (size_t i = 0; i < n; i++) out_ch(o, s[i]);
}

static void out_num(out_t *o, unsigned long long v, int base, int upper,
                    int width, int zero, int negative) {
    char tmp[32];
    const char *digits = upper ? "0123456789ABCDEF" : "0123456789abcdef";
    int n = 0;
    if (v == 0) tmp[n++] = '0';
    while (v) { tmp[n++] = digits[v % (unsigned)base]; v /= (unsigned)base; }
    int total = n + (negative ? 1 : 0);
    if (!zero) {
        for (int i = total; i < width; i++) out_ch(o, ' ');
    }
    if (negative) out_ch(o, '-');
    if (zero) {
        for (int i = total; i < width; i++) out_ch(o, '0');
    }
    while (n) out_ch(o, tmp[--n]);
}

int vsnprintf(char *buf, size_t n, const char *fmt, va_list ap) {
    out_t o = { buf, n, 0 };
    for (; *fmt; fmt++) {
        if (*fmt != '%') { out_ch(&o, *fmt); continue; }
        fmt++;
        if (*fmt == '%') { out_ch(&o, '%'); continue; }

        int left = 0, zero = 0, width = 0, lng = 0;
        for (;; fmt++) {
            if (*fmt == '-') left = 1;
            else if (*fmt == '0') zero = 1;
            else break;
        }
        while (*fmt >= '0' && *fmt <= '9') { width = width * 10 + (*fmt - '0'); fmt++; }
        while (*fmt == 'l') { lng++; fmt++; }
        if (*fmt == 'z') { lng = 2; fmt++; }
        if (*fmt == 'h') { fmt++; }
        char spec = *fmt;
        if (!spec) break;

        int neg = 0;
        unsigned long long uv = 0;
        const char *str = NULL;
        int ch = 0;
        switch (spec) {
        case 'd':
        case 'i': {
            long long sv = (lng >= 2) ? va_arg(ap, long long) : (long long)va_arg(ap, int);
            if (sv < 0) { neg = 1; uv = (unsigned long long)(-(sv + 1)) + 1ULL; }
            else uv = (unsigned long long)sv;
            out_num(&o, uv, 10, 0, width, zero && !left, neg);
            break;
        }
        case 'u':
            uv = (lng >= 2) ? va_arg(ap, unsigned long long)
                            : (unsigned long long)va_arg(ap, unsigned int);
            out_num(&o, uv, 10, 0, width, zero && !left, 0);
            break;
        case 'x':
        case 'X':
            uv = (lng >= 2) ? va_arg(ap, unsigned long long)
                            : (unsigned long long)va_arg(ap, unsigned int);
            out_num(&o, uv, 16, spec == 'X', width, zero && !left, 0);
            break;
        case 'o':
            uv = (lng >= 2) ? va_arg(ap, unsigned long long)
                            : (unsigned long long)va_arg(ap, unsigned int);
            out_num(&o, uv, 8, 0, width, zero && !left, 0);
            break;
        case 'p':
            uv = (unsigned long long)(unsigned long)va_arg(ap, void *);
            out_str(&o, "0x", 2);
            out_num(&o, uv, 16, 0, (width > 2 ? width - 2 : 16), 1, 0);
            break;
        case 'c':
            ch = va_arg(ap, int);
            out_ch(&o, (char)ch);
            break;
        case 's':
            str = va_arg(ap, const char *);
            if (!str) str = "(null)";
            {
                size_t sl = strlen(str);
                if (!left && width > (int)sl) {
                    for (int i = (int)sl; i < width; i++) out_ch(&o, ' ');
                }
                out_str(&o, str, sl);
                if (left && width > (int)sl) {
                    for (int i = (int)sl; i < width; i++) out_ch(&o, ' ');
                }
            }
            break;
        default:
            out_ch(&o, '%');
            out_ch(&o, spec);
            break;
        }
    }
    if (n) buf[o.len < n ? o.len : n - 1] = 0;
    return (int)o.len;
}

int snprintf(char *buf, size_t n, const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    int r = vsnprintf(buf, n, fmt, ap);
    va_end(ap);
    return r;
}

int sprintf(char *buf, const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    int r = vsnprintf(buf, (size_t)-1, fmt, ap);
    va_end(ap);
    return r;
}

int printf(const char *fmt, ...) {
    char buf[512];
    va_list ap;
    va_start(ap, fmt);
    int n = vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    size_t out = (size_t)n < sizeof(buf) ? (size_t)n : sizeof(buf) - 1;
    if (out && write(1, buf, out) < 0) return -1;
    return n;
}

int fprintf(FILE *f, const char *fmt, ...) {
    char buf[512];
    va_list ap;
    va_start(ap, fmt);
    int n = vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    size_t out = (size_t)n < sizeof(buf) ? (size_t)n : sizeof(buf) - 1;
    if (out && write(f ? f->fd : 2, buf, out) < 0) return -1;
    return n;
}

int puts(const char *s) {
    size_t n = strlen(s);
    if (write(1, s, n) < 0) return EOF;
    if (write(1, "\n", 1) < 0) return EOF;
    return (int)n + 1;
}

int putchar(int c) {
    char ch = (char)c;
    if (write(1, &ch, 1) < 0) return EOF;
    return (unsigned char)ch;
}

int fputc(int c, FILE *f) {
    char ch = (char)c;
    if (write(f->fd, &ch, 1) < 0) { f->err = 1; return EOF; }
    return (unsigned char)ch;
}

int fgetc(FILE *f) {
    unsigned char c;
    if (f->ungot >= 0) { int u = f->ungot; f->ungot = -1; return u; }
    ssize_t r = read(f->fd, &c, 1);
    if (r <= 0) { if (r == 0) f->eof = 1; else f->err = 1; return EOF; }
    return c;
}

int getchar(void) { return fgetc(stdin); }

ssize_t fread(void *ptr, size_t size, size_t nmemb, FILE *f) {
    size_t total = size * nmemb;
    if (!total) return 0;
    ssize_t r = read(f->fd, ptr, total);
    if (r < 0) { f->err = 1; return 0; }
    if ((size_t)r < total) f->eof = 1;
    return (ssize_t)((size_t)r / size);
}

ssize_t fwrite(const void *ptr, size_t size, size_t nmemb, FILE *f) {
    size_t total = size * nmemb;
    if (!total) return 0;
    ssize_t r = write(f->fd, ptr, total);
    if (r < 0) { f->err = 1; return 0; }
    return (ssize_t)((size_t)r / size);
}

char *fgets(char *s, int n, FILE *f) {
    if (n <= 0) return NULL;
    int i = 0;
    while (i < n - 1) {
        int c = fgetc(f);
        if (c == EOF) break;
        s[i++] = (char)c;
        if (c == '\n') break;
    }
    s[i] = 0;
    return i ? s : NULL;
}

int fseek(FILE *f, long off, int whence) {
    if (lseek(f->fd, off, whence) < 0) { f->err = 1; return -1; }
    f->eof = 0;
    f->ungot = -1;
    return 0;
}

long ftell(FILE *f) { return (long)lseek(f->fd, 0, 1); }
int feof(FILE *f) { return f->eof; }
int ferror(FILE *f) { return f->err; }
void clearerr(FILE *f) { f->eof = 0; f->err = 0; }

FILE *fopen(const char *path, const char *mode) {
    int flags;
    switch (mode[0]) {
    case 'r': flags = (mode[1] == '+') ? O_RDWR : O_RDONLY; break;
    case 'w': flags = (mode[1] == '+') ? (O_RDWR | O_CREAT) : (O_WRONLY | O_CREAT); break;
    case 'a': flags = (mode[1] == '+') ? (O_RDWR | O_CREAT) : (O_WRONLY | O_CREAT); break;
    default: return NULL;
    }
    int fd = open(path, flags);
    if (fd < 0) return NULL;
    FILE *f = (FILE *)malloc(sizeof(FILE));
    if (!f) { close(fd); return NULL; }
    f->fd = fd;
    f->eof = 0;
    f->err = 0;
    f->ungot = -1;
    if (mode[0] == 'a') lseek(fd, 0, 2);
    return f;
}

int fclose(FILE *f) {
    if (!f) return -1;
    int r = close(f->fd);
    if (f != stdin && f != stdout && f != stderr) free(f);
    return r;
}
