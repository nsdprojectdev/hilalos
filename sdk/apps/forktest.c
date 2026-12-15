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

    /* nested fork chain: child forks grandchild, grandchild
     * execve()s libctest and exits 0; statuses unwind level by
     * level (7 from the child, 0 from the grandchild). */
    p = fork();
    if (p == 0) {
        int gp = fork();
        if (gp == 0) {
            execve("libctest.elf", 0, 0);
            _exit(31);
        }
        if (gp < 0) _exit(32);
        int gst = -1;
        int gw = wait(&gst);
        if (gw != gp || gst != 0) _exit(33);
        _exit(7);
    }
    if (p < 0) { printf("FAIL fork L\n"); fails++; }
    else {
        st = -1; w = wait(&st);
        printf("L chain wait=%d (child %d) status=%d\n", w, p, st);
        if (w != p || st != 7) fails++;
    }

    /* two zombies: pid-selective wait must reap in asked order */
    {
        int p1 = fork();
        if (p1 == 0) _exit(11);
        int p2 = p1 >= 0 ? fork() : -1;
        if (p2 == 0) _exit(22);
        if (p1 < 0 || p2 < 0) { printf("FAIL fork M\n"); fails++; }
        else {
            st = -1; w = waitpid(p2, &st);
            printf("M waitpid(second) w=%d status=%d\n", w, st);
            if (w != p2 || st != 22) fails++;
            st = -1; w = waitpid(p1, &st);
            printf("M waitpid(first) w=%d status=%d\n", w, st);
            if (w != p1 || st != 11) fails++;
            st = -1; w = wait(&st);
            if (w != -1) { printf("M extra wait w=%d\n", w); fails++; }
        }
    }

    /* pipeline shape: writer child fills a pipe and exits; the
     * resumed parent drains it (coroutine-sequential pipe use). */
    {
        int fds[2];
        if (pipe(fds) != 0) { printf("N pipe failed\n"); fails++; }
        else {
            p = fork();
            if (p == 0) {
                close(fds[0]);
                write(fds[1], "alpha\nbeta\n", 12);
                close(fds[1]);
                _exit(3);
            }
            close(fds[1]);
            char buf[16] = {0};
            int r = read(fds[0], buf, 12);
            st = -1; w = wait(&st);
            printf("N pipe read=%d wait=%d status=%d data=%.5s/%.4s\n",
                   r, w, st, buf, buf + 6);
            if (r != 12 || buf[0] != 'a' || buf[6] != 'b' || st != 3) fails++;
            close(fds[0]);
        }
    }

    /* 3-deep fork tree soak (5 rounds): statuses 40+it (leaf),
     * 20+it (mid), 10+it (top) must unwind exactly each round. */
    for (int it = 0; it < 5; it++) {
        int ap = fork();
        if (ap == 0) {
            int bp = fork();
            if (bp == 0) {
                int cp = fork();
                if (cp == 0) _exit(40 + it);
                if (cp < 0) _exit(43);
                int cst = -1;
                int cw = wait(&cst);
                if (cw != cp || cst != 40 + it) _exit(41);
                _exit(20 + it);
            }
            if (bp < 0) _exit(42);
            int bst = -1;
            int bw = wait(&bst);
            if (bw != bp || bst != 20 + it) _exit(44);
            _exit(10 + it);
        }
        if (ap < 0) { printf("O fork fail iter %d\n", it); fails++; break; }
        st = -1; w = wait(&st);
        if (w != ap || st != 10 + it) {
            printf("O iter %d wait=%d want pid=%d status=%d want %d\n", it, w, ap, st, 10 + it);
            fails++;
        }
    }
    if (!fails) printf("O soak tree ok\n");

    printf("G parent pid=%d done fails=%d\n", getpid(), fails);
    return fails;
}
