#include <stdio.h>
#include <unistd.h>

int main(void) {
    int fails = 0;
    printf("A parent pid=%d\n", getpid());

    int p = fork();
    if (p == 0) {
        printf("B child pid=%d\n", getpid());
        _exit(7);
    }
    if (p < 0) { printf("FAIL fork\n"); return 1; }
    printf("C parent resumed child=%d\n", p);
    int st = -1;
    int w = wait(&st);
    printf("D wait=%d status=%d\n", w, st);
    if (w != 2 || st != 7) fails++;

    p = fork();
    if (p == 0) {
        execve("libctest.elf", 0, 0);
        printf("E execve failed\n");
        _exit(3);
    }
    if (p < 0) { printf("FAIL fork2\n"); return 1; }
    st = -1;
    w = wait(&st);
    printf("F exec child done wait=%d status=%d\n", w, st);
    if (w != 2 || st != 0) fails++;

    printf("G parent pid=%d done fails=%d\n", getpid(), fails);
    return fails;
}
