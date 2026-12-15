#include <unistd.h>
#include <fcntl.h>
#include <errno.h>
#include <sys/mman.h>
#include <syscall_nums.h>

int errno;

static long sc3(long n, long a, long b, long c) {
    long r;
    __asm__ volatile("int $0x80"
                     : "=a"(r)
                     : "a"(n), "D"(a), "S"(b), "d"(c)
                     : "rcx", "r11", "memory");
    return r;
}

static long sc1(long n, long a) { return sc3(n, a, 0, 0); }

static long sc4(long n, long a, long b, long c, long d) {
    long r;
    __asm__ volatile("int $0x80"
                     : "=a"(r)
                     : "a"(n), "D"(a), "S"(b), "d"(c), "c"(d)
                     : "r11", "memory");
    return r;
}

ssize_t read(int fd, void *buf, size_t n) {
    long r = sc3(SYS_READ, fd, (long)buf, (long)n);
    if (r < 0) { errno = EBADF; return -1; }
    return r;
}

ssize_t write(int fd, const void *buf, size_t n) {
    long r = sc3(SYS_WRITE, fd, (long)buf, (long)n);
    if (r < 0) { errno = EBADF; return -1; }
    return r;
}

int open(const char *path, int flags) {
    long r = sc3(SYS_OPEN, (long)path, (flags & O_CREAT) ? SYS_OPEN_CREAT : 0, 0);
    if (r < 0) { errno = ENOENT; return -1; }
    return (int)r;
}

int close(int fd) {
    long r = sc1(SYS_CLOSE, fd);
    if (r < 0) { errno = EBADF; return -1; }
    return 0;
}

off_t lseek(int fd, off_t off, int whence) {
    long r = sc3(SYS_SEEK, fd, off, whence);
    if (r < 0) { errno = EINVAL; return -1; }
    return r;
}

int ftruncate(int fd, off_t len) {
    long r = sc3(SYS_TRUNCATE, fd, len, 0);
    if (r < 0) { errno = EINVAL; return -1; }
    return (int)r;
}

int getpid(void) {
    return (int)sc1(SYS_GETPID, 0);
}

int fork(void) {
    long r = sc1(SYS_FORK, 0);
    if (r < 0) { errno = ENOSYS; return -1; }
    return (int)r;
}

int waitpid(int pid, int *status) {
    long r = sc3(SYS_WAIT, pid, (long)status, 0);
    if (r < 0) { errno = ECHILD; return -1; }
    return (int)r;
}

int wait(int *status) {
    return waitpid(0, status);
}

int execve(const char *path, char *const argv[], char *const envp[]) {
    (void)argv; (void)envp; /* new image starts with arg = 0 */
    long r = sc1(SYS_EXECVE, (long)path);
    if (r < 0) { errno = ENOENT; return -1; }
    return (int)r; /* unreachable on success */
}

unsigned long gettick(void) {
    return (unsigned long)sc1(SYS_GET_TICK, 0);
}

int getkey(void) {
    long r = sc1(SYS_GETKEY, 0);
    return (r < 0) ? -1 : (int)(r & 0xFF);
}

int sleep(unsigned int seconds) {
    return (int)sc1(SYS_SLEEP, (long)seconds * 1000UL);
}

int usleep(unsigned int usec) {
    return (int)sc1(SYS_SLEEP, (long)(usec / 1000));
}

void _exit(int status) {
    sc1(SYS_EXIT, status);
    for (;;) __asm__ volatile("hlt");
}

void exit(int status) {
    _exit(status);
}

int brk(void *addr) {
    long r = sc1(SYS_BRK, (long)addr);
    if (r < 0) { errno = ENOMEM; return -1; }
    return 0;
}

void *mmap(void *addr, size_t len, int prot, int flags, int fd, off_t off) {
    (void)flags; (void)fd; (void)off;
    long r = sc3(SYS_MMAP, (long)addr, (long)len, (long)prot);
    if (r < 0) { errno = ENOMEM; return MAP_FAILED; }
    return (void *)r;
}

int munmap(void *addr, size_t len) {
    long r = sc3(SYS_MUNMAP, (long)addr, (long)len, 0);
    if (r < 0) { errno = EINVAL; return -1; }
    return 0;
}

static char *heap_cur;
static char *heap_end;

void *sbrk(long inc) {
    if (!heap_cur) {
        heap_cur = (char *)0x50000000UL;
        heap_end = heap_cur;
    }
    if (inc == 0) return heap_cur;
    char *old = heap_cur;
    char *want = heap_cur + inc;
    if (want > heap_end) {
        char *new_end = (char *)(((unsigned long)want + 4095UL) & ~4095UL);
        if (brk(new_end) != 0) return (void *)-1;
        heap_end = new_end;
    }
    heap_cur = want;
    return old;
}

/* --- sockets (single-connection kernel TCP, HilalOS v1) --- */

/* Parse dotted-quad IPv4 into the kernel's network-order u32.
 * Returns (int)ip, or -1 on malformed input. */
int inet_addr(const char *s) {
    unsigned int v = 0, part = 0;
    int parts = 0;
    if (!s) return -1;
    for (;;) {
        char c = *s++;
        if (c >= '0' && c <= '9') {
            part = part * 10 + (unsigned)(c - '0');
            if (part > 255) return -1;
        } else if (c == '.' || c == 0) {
            v = (v << 8) | part;
            part = 0;
            parts++;
            if (c == 0) break;
            if (parts >= 4) return -1;
        } else {
            return -1;
        }
    }
    return parts == 4 ? (int)v : -1;
}

int socket(void) {
    long r = sc1(SYS_SOCKET, 0);
    if (r < 0) { errno = EINVAL; return -1; }
    return (int)r;
}

int connect_ip(int fd, unsigned int ip, int port) {
    long r = sc3(SYS_CONNECT, fd, (long)ip, port);
    if (r < 0) { errno = EIO; return -1; }
    return (int)r;
}

int connect(int fd, const char *ip, int port) {
    int v = inet_addr(ip);
    if (v == -1) { errno = EINVAL; return -1; }
    return connect_ip(fd, (unsigned int)v, port);
}

int send(int fd, const void *buf, size_t len) {
    long r = sc3(SYS_SEND, fd, (long)buf, (long)len);
    if (r < 0) { errno = EIO; return -1; }
    return (int)r;
}

int recv(int fd, void *buf, size_t len, int timeout_ticks) {
    long r = sc4(SYS_RECV, fd, (long)buf, (long)len, timeout_ticks);
    if (r < 0) { errno = EIO; return -1; }
    return (int)r;
}

int dns_resolve_host(const char *name, unsigned int *out_ip) {
    long r = sc3(SYS_DNS, (long)name, (long)out_ip, 0);
    if (r < 0) { errno = EIO; return -1; }
    return (int)r;
}
