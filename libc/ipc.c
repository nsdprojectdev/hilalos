#include <unistd.h>
#include <errno.h>
#include <sys/ipc.h>
#include <syscall_nums.h>

static long sc3(long n, long a, long b, long c) {
    long r;
    __asm__ volatile("int $0x80"
                     : "=a"(r)
                     : "a"(n), "D"(a), "S"(b), "d"(c)
                     : "rcx", "r11", "memory");
    return r;
}

static long sc1(long n, long a) { return sc3(n, a, 0, 0); }

int pipe(int fds[2]) {
    long r = sc1(SYS_PIPE, (long)fds);
    if (r < 0) { errno = EMFILE; return -1; }
    return 0;
}

int mq_create(void) {
    long r = sc1(SYS_MQ_CREATE, 0);
    if (r < 0) { errno = ENOMEM; return -1; }
    return (int)r;
}

int mq_send(int id, const void *buf, unsigned int len) {
    long r = sc3(SYS_MQ_SEND, id, (long)buf, (long)len);
    if (r < 0) { errno = EINVAL; return -1; }
    return (int)r;
}

int mq_recv(int id, void *buf, unsigned int len) {
    long r = sc3(SYS_MQ_RECV, id, (long)buf, (long)len);
    if (r < 0) { errno = EAGAIN; return -1; }
    return (int)r;
}

int mq_destroy(int id) {
    long r = sc1(SYS_MQ_DESTROY, id);
    if (r < 0) { errno = EINVAL; return -1; }
    return 0;
}

int shmget(unsigned int size) {
    long r = sc1(SYS_SHMGET, (long)size);
    if (r < 0) { errno = ENOMEM; return -1; }
    return (int)r;
}

void *shmat(int id) {
    long r = sc1(SYS_SHMAT, id);
    if (r < 0) { errno = EINVAL; return (void *)-1; }
    return (void *)r;
}

int shmdt(void *addr) {
    long r = sc1(SYS_SHMDT, (long)addr);
    if (r < 0) { errno = EINVAL; return -1; }
    return 0;
}

int shmctl(int id) {
    long r = sc1(SYS_SHMCTL, id);
    if (r < 0) { errno = EINVAL; return -1; }
    return 0;
}
