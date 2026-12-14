#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <fcntl.h>

int main(void) {
    printf("=== HilalOS libc demo ===\n");
    printf("pid=%d tick=%lu\n", getpid(), gettick());

    char *p = (char *)malloc(128);
    char *q = (char *)malloc(256);
    if (!p || !q) {
        printf("malloc FAILED\n");
        return 1;
    }
    strcpy(p, "heap works");
    memset(q, 'A', 32);
    q[32] = 0;
    printf("malloc p=%p q=%p p='%s' qlen=%lu\n", p, q, p, (unsigned long)strlen(q));
    free(p);
    free(q);

    int fd = open("NOTE.TXT", O_RDONLY);
    if (fd >= 0) {
        char buf[64];
        int n = (int)read(fd, buf, sizeof(buf) - 1);
        if (n > 0) {
            buf[n] = 0;
            printf("NOTE.TXT (%d): %s", n, buf);
            if (buf[n - 1] != '\n') putchar('\n');
        }
        close(fd);
    } else {
        printf("NOTE.TXT not found\n");
    }

    FILE *f = fopen("HELLO.TXT", "r");
    if (f) {
        char line[80];
        while (fgets(line, sizeof(line), f)) printf("HELLO> %s", line);
        fclose(f);
    }

    printf("printf: %%d=%d %%u=%u %%x=%x %%s=%s %%c=%c\n",
           42, 42u, 0xBEEFu, "str", 'Z');
    printf("=== libc demo done ===\n");
    return 0;
}
