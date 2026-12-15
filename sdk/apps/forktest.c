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

    /* fd sharing: parent and child share the same file offset */
    {
        int fd = open("NOTE.TXT", 0);
        if (fd < 0) { printf("H open NOTE failed\n"); fails++; }
        else {
            char b[4] = {0, 0, 0, 0};
            read(fd, b, 3); /* "wri", shared offset -> 3 */
            p = fork();
            if (p == 0) {
                char cb[4] = {0, 0, 0, 0};
                read(fd, cb, 3); /* shared offset: "tte" */
                printf("H child read=%s\n", cb);
                if (cb[0] != 't' || cb[1] != 't' || cb[2] != 'e') _exit(21);
                _exit(0);
            }
            st = -1; w = wait(&st);
            char pb[4] = {0, 0, 0, 0};
            read(fd, pb, 3); /* parent continues at shared offset: "n-o" */
            printf("I parent read=%s wait=%d status=%d\n", pb, w, st);
            if (pb[0] != 'n' || pb[1] != '-' || pb[2] != 'o' || st != 0) fails++;
            close(fd);
        }
    }

    /* child fault: parent survives, wait status = 139 */
    p = fork();
    if (p == 0) {
        volatile int *bad = (volatile int *)0;
        *bad = 42;
        _exit(0);
    }
    st = -1; w = wait(&st);
    printf("J fault child wait=%d status=%d\n", w, st);
    if (w != 2 || st != 139) fails++;

    /* fd pool still sane after fault teardown */
    {
        int fd = open("NOTE.TXT", 0);
        char b[4] = {0, 0, 0, 0};
        if (fd < 0 || read(fd, b, 3) != 3 || b[0] != 'w' || b[1] != 'r' || b[2] != 'i') {
            printf("K post-fault read failed\n");
            fails++;
        } else {
            printf("K post-fault read=%s\n", b);
        }
        if (fd >= 0) close(fd);
    }

    printf("G parent pid=%d done fails=%d\n", getpid(), fails);
    return fails;
}
