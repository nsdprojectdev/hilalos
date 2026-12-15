#ifndef _UNISTD_H
#define _UNISTD_H

#include <stddef.h>
#include <sys/types.h>

#define STDIN_FILENO  0
#define STDOUT_FILENO 1
#define STDERR_FILENO 2

ssize_t read(int fd, void *buf, size_t n);
ssize_t write(int fd, const void *buf, size_t n);
int     open(const char *path, int flags);
int     close(int fd);
off_t   lseek(int fd, off_t off, int whence);
int     ftruncate(int fd, off_t len);

int     getpid(void);
int     fork(void);
int     wait(int *status);
int     waitpid(int pid, int *status);
int     execve(const char *path, char *const argv[], char *const envp[]);
unsigned long gettick(void);
int     getkey(void);
int     sleep(unsigned int seconds);
int     usleep(unsigned int usec);
int     pipe(int fds[2]);
int     inet_addr(const char *s);
int     socket(void);
int     connect(int fd, const char *ip, int port);
int     connect_ip(int fd, unsigned int ip, int port);
int     send(int fd, const void *buf, size_t len);
int     recv(int fd, void *buf, size_t len, int timeout_ticks);
int     dns_resolve_host(const char *name, unsigned int *out_ip);

void    _exit(int status) __attribute__((noreturn));
void   *sbrk(long inc);
int     brk(void *addr);

#endif
