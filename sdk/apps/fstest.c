#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <fcntl.h>

static int check(const char *name, int ok) {
    printf("[%s] %s\n", ok ? "OK" : "FAIL", name);
    return ok ? 0 : 1;
}

int main(void) {
    int fails = 0;

    fails += check("strlen", strlen("hilal") == 5);
    fails += check("strcmp", strcmp("abc", "abc") == 0 && strcmp("a", "b") < 0);
    fails += check("snprintf", ({
        char b[64];
        int n = snprintf(b, sizeof(b), "%s-%d-%x", "v", 7, 255);
        n == 6 && strcmp(b, "v-7-ff") == 0;
    }));

    char *a = malloc(1000);
    char *b = malloc(2000);
    fails += check("malloc", a != NULL && b != NULL && (char *)b > (char *)a);
    memset(a, 0x5A, 1000);
    fails += check("memset", (unsigned char)a[999] == 0x5A);
    free(a);
    char *c = malloc(500);
    fails += check("malloc reuse", c != NULL);
    free(b);
    free(c);

    int fd = open("NOTE.TXT", O_RDONLY);
    fails += check("open NOTE.TXT", fd >= 0);
    if (fd >= 0) {
        char buf[32];
        int n = (int)read(fd, buf, 8);
        fails += check("read 8", n == 8);
        off_t o = lseek(fd, 0, 0);
        fails += check("lseek 0", o == 0);
        n = (int)read(fd, buf, sizeof(buf) - 1);
        fails += check("read rest", n > 0);
        close(fd);
    }

    FILE *f = fopen("NOTE.TXT", "r");
    fails += check("fopen", f != NULL);
    if (f) {
        char line[128];
        fails += check("fgets", fgets(line, sizeof(line), f) != NULL);
        fails += check("feof false", !feof(f));
        fclose(f);
    }

    fails += check("atoi", atoi("-123") == -123);
    fails += check("strtol hex", strtol("0x2A", NULL, 0) == 42);

    printf("fstest: %d failure(s), tick=%lu\n", fails, gettick());
    return fails ? 1 : 0;
}
