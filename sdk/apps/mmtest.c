#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <sys/mman.h>

static int fail;
static void check(const char *name, int ok) {
    printf("[%s] %s\n", ok ? "OK" : "FAIL", name);
    if (!ok) fail++;
}

int main(void) {
    const size_t len = 64 * 1024;
    volatile unsigned char *p = (volatile unsigned char *)mmap(
        NULL, len, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    check("mmap 64K", p != MAP_FAILED);
    if (p == MAP_FAILED) return 1;

    int zero = 1;
    for (size_t i = 0; i < len; i += 4096) if (p[i] != 0) zero = 0;
    check("demand zero pages", zero);

    for (size_t i = 0; i < len; i += 4096) p[i] = (unsigned char)(i >> 12);
    int pattern = 1;
    for (size_t i = 0; i < len; i += 4096)
        if (p[i] != (unsigned char)(i >> 12)) pattern = 0;
    check("mmap write/read", pattern);

    volatile unsigned char *q = (volatile unsigned char *)mmap(
        NULL, 32 * 1024, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    check("second mmap", q != MAP_FAILED && q != p);
    if (q != MAP_FAILED) {
        q[0] = 0x5A;
        check("second mmap write", q[0] == 0x5A);
        check("munmap second", munmap((void *)q, 32 * 1024) == 0);
    }

    check("munmap", munmap((void *)p, len) == 0);

    size_t big = 1024 * 1024;
    volatile unsigned char *h = (volatile unsigned char *)malloc(big);
    check("malloc 1MB", h != NULL);
    if (h) {
        for (size_t i = 0; i < big; i += 4096) h[i] = (unsigned char)(i >> 12);
        int ok = 1;
        for (size_t i = 0; i < big; i += 4096)
            if (h[i] != (unsigned char)(i >> 12)) ok = 0;
        check("heap demand pages", ok);
        free((void *)h);
    }

    void *bad = mmap(NULL, 512UL * 1024 * 1024, PROT_READ,
                     MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    check("mmap limit", bad == MAP_FAILED);

    printf("mmtest: %d failure(s), tick=%lu\n", fail, gettick());
    return fail ? 1 : 0;
}
