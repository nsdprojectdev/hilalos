#include <stdio.h>
#include <string.h>
#include <unistd.h>
#include <sys/ipc.h>

static int fail;
static void check(const char *name, int ok) {
    printf("[%s] %s\n", ok ? "OK" : "FAIL", name);
    if (!ok) fail++;
}

int main(void) {
    int fds[2];
    check("pipe", pipe(fds) == 0);
    const char *msg = "hello pipe";
    unsigned int mlen = (unsigned int)strlen(msg);
    check("pipe write", write(fds[1], msg, mlen) == (long)mlen);
    char buf[64];
    int n = (int)read(fds[0], buf, sizeof buf);
    check("pipe read len", n == (int)mlen);
    if (n < 0) n = 0;
    buf[n] = 0;
    check("pipe data", strcmp(buf, msg) == 0);
    check("pipe close w", close(fds[1]) == 0);
    check("pipe EOF", read(fds[0], buf, sizeof buf) == 0);
    check("pipe close r", close(fds[0]) == 0);

    int q = mq_create();
    check("mq create", q >= 0);
    if (q >= 0) {
        check("mq send 1", mq_send(q, "alpha", 5) == 0);
        check("mq send 2", mq_send(q, "bravo!", 6) == 0);
        char m[64];
        int r = mq_recv(q, m, sizeof m);
        check("mq recv 1 len", r == 5);
        if (r > 0) m[r] = 0; else m[0] = 0;
        check("mq recv 1 data", strcmp(m, "alpha") == 0);
        r = mq_recv(q, m, sizeof m);
        check("mq recv 2 len", r == 6);
        if (r > 0) m[r] = 0; else m[0] = 0;
        check("mq recv 2 data", strcmp(m, "bravo!") == 0);
        check("mq destroy", mq_destroy(q) == 0);
    }

    int sh = shmget(8192);
    check("shmget", sh >= 0);
    if (sh >= 0) {
        unsigned char *a = (unsigned char *)shmat(sh);
        check("shmat", a != (void *)-1);
        if (a != (void *)-1) {
            a[0] = 0x11;
            a[4096] = 0x22;
            check("shm write", a[0] == 0x11 && a[4096] == 0x22);
            check("shmdt", shmdt(a) == 0);
        }
        unsigned char *b = (unsigned char *)shmat(sh);
        check("shm reattach", b != (void *)-1);
        if (b != (void *)-1) {
            check("shm persists", b[0] == 0x11 && b[4096] == 0x22);
            check("shmdt 2", shmdt(b) == 0);
        }
        check("shmctl", shmctl(sh) == 0);
    }

    printf("ipctest: %d failure(s), tick=%lu\n", fail, gettick());
    return fail ? 1 : 0;
}
