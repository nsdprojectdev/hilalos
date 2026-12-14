#include <stdlib.h>
#include <string.h>
#include <unistd.h>

/* Simple contiguous-arena allocator on top of brk(). */

typedef struct block {
    size_t size;          /* payload bytes */
    struct block *next;
    unsigned int free;
    unsigned int pad;
    unsigned long magic;
} block_t;

#define BLK_MAGIC 0x484C424BUL /* "HLBK" */
#define ALIGN16(x) (((x) + 15UL) & ~15UL)
#define HDR sizeof(block_t)

static block_t *heap_head;

static block_t *more_core(size_t need) {
    size_t chunk = need + HDR;
    if (chunk < 65536) chunk = 65536;
    chunk = ALIGN16(chunk);
    void *p = sbrk((long)chunk);
    if (p == (void *)-1) return NULL;
    block_t *b = (block_t *)p;
    b->size = chunk - HDR;
    b->next = NULL;
    b->free = 1;
    b->pad = 0;
    b->magic = BLK_MAGIC;
    if (!heap_head) {
        heap_head = b;
    } else {
        block_t *t = heap_head;
        while (t->next) t = t->next;
        t->next = b;
    }
    return b;
}

void *malloc(size_t n) {
    if (n == 0) return NULL;
    n = ALIGN16(n);
    block_t *b = heap_head;
    while (b) {
        if (b->free && b->size >= n) break;
        b = b->next;
    }
    if (!b) {
        b = more_core(n);
        if (!b) return NULL;
    }
    if (b->size >= n + HDR + 16) {
        block_t *nb = (block_t *)((char *)b + HDR + n);
        nb->size = b->size - n - HDR;
        nb->next = b->next;
        nb->free = 1;
        nb->pad = 0;
        nb->magic = BLK_MAGIC;
        b->next = nb;
        b->size = n;
    }
    b->free = 0;
    return (void *)((char *)b + HDR);
}

void free(void *ptr) {
    if (!ptr) return;
    block_t *b = (block_t *)((char *)ptr - HDR);
    if (b->magic != BLK_MAGIC) return;
    b->free = 1;
    /* coalesce with following blocks */
    while (b->next && b->next->free &&
           (char *)b + HDR + b->size == (char *)b->next) {
        b->size += HDR + b->next->size;
        b->next = b->next->next;
    }
}

void *calloc(size_t nmemb, size_t size) {
    if (nmemb && size > (size_t)-1 / nmemb) return NULL;
    size_t total = nmemb * size;
    void *p = malloc(total);
    if (p) memset(p, 0, total);
    return p;
}

void *realloc(void *ptr, size_t n) {
    if (!ptr) return malloc(n);
    if (n == 0) { free(ptr); return NULL; }
    block_t *b = (block_t *)((char *)ptr - HDR);
    if (b->magic != BLK_MAGIC) return NULL;
    if (b->size >= n) return ptr;
    void *np = malloc(n);
    if (!np) return NULL;
    memcpy(np, ptr, b->size);
    free(ptr);
    return np;
}

void abort(void) {
    _exit(134);
    for (;;) __asm__ volatile("hlt");
}

int atoi(const char *s) { return (int)strtol(s, NULL, 10); }
long atol(const char *s) { return strtol(s, NULL, 10); }

long strtol(const char *s, char **end, int base) {
    const char *p = s;
    int neg = 0;
    long v = 0;
    while (*p == ' ' || *p == '\t' || *p == '\n' || *p == '\r') p++;
    if (*p == '-') { neg = 1; p++; }
    else if (*p == '+') p++;
    if ((base == 0 || base == 16) && p[0] == '0' && (p[1] == 'x' || p[1] == 'X')) {
        p += 2; base = 16;
    } else if (base == 0) {
        base = (p[0] == '0') ? 8 : 10;
    }
    if (base < 2 || base > 36) { if (end) *end = (char *)s; return 0; }
    for (;; p++) {
        int c = (unsigned char)*p, d;
        if (c >= '0' && c <= '9') d = c - '0';
        else if (c >= 'a' && c <= 'z') d = c - 'a' + 10;
        else if (c >= 'A' && c <= 'Z') d = c - 'A' + 10;
        else break;
        if (d >= base) break;
        v = v * base + d;
    }
    if (end) *end = (char *)p;
    return neg ? -v : v;
}

unsigned long strtoul(const char *s, char **end, int base) {
    const char *p = s;
    unsigned long v = 0;
    while (*p == ' ' || *p == '\t' || *p == '\n' || *p == '\r') p++;
    if (*p == '+') p++;
    if ((base == 0 || base == 16) && p[0] == '0' && (p[1] == 'x' || p[1] == 'X')) {
        p += 2; base = 16;
    } else if (base == 0) {
        base = (p[0] == '0') ? 8 : 10;
    }
    if (base < 2 || base > 36) { if (end) *end = (char *)s; return 0; }
    for (;; p++) {
        int c = (unsigned char)*p, d;
        if (c >= '0' && c <= '9') d = c - '0';
        else if (c >= 'a' && c <= 'z') d = c - 'a' + 10;
        else if (c >= 'A' && c <= 'Z') d = c - 'A' + 10;
        else break;
        if (d >= base) break;
        v = v * (unsigned long)base + (unsigned long)d;
    }
    if (end) *end = (char *)p;
    return v;
}

int abs(int x) { return x < 0 ? -x : x; }
long labs(long x) { return x < 0 ? -x : x; }

static unsigned long rng_state = 1;
int rand(void) {
    rng_state = rng_state * 1103515245UL + 12345UL;
    return (int)((rng_state >> 16) & 0x7FFFFFFFUL);
}
void srand(unsigned int seed) { rng_state = seed ? seed : 1; }

void qsort(void *base, size_t n, size_t size,
           int (*cmp)(const void *, const void *)) {
    char *a = (char *)base;
    for (size_t i = 1; i < n; i++) {
        for (size_t j = i; j > 0; j--) {
            if (cmp(a + (j - 1) * size, a + j * size) <= 0) break;
            char tmp[64];
            char *x = a + (j - 1) * size, *y = a + j * size;
            for (size_t k = 0; k < size; k++) {
                tmp[k % sizeof(tmp)] = x[k];
                x[k] = y[k];
                y[k] = tmp[k % sizeof(tmp)];
            }
        }
    }
}
