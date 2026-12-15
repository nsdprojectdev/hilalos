#ifndef SYSCALL_NUMS_H
#define SYSCALL_NUMS_H

/* Shared HilalOS syscall numbers (kernel <-> user libc).
 * ABI: rax = number, rdi/rsi/rdx = args, return in rax. int 0x80. */

#define SYS_EXIT     0
#define SYS_WRITE    1
#define SYS_GET_TICK 2
#define SYS_READ     3
#define SYS_OPEN     4
#define SYS_CLOSE    5
#define SYS_SEEK     6
#define SYS_SLEEP    7
#define SYS_GETKEY   8
#define SYS_GETPID   9
#define SYS_BRK      10
#define SYS_MMAP     11
#define SYS_MUNMAP   12
#define SYS_PIPE     13
#define SYS_MQ_CREATE  14
#define SYS_MQ_SEND    15
#define SYS_MQ_RECV    16
#define SYS_MQ_DESTROY 17
#define SYS_SHMGET   18
#define SYS_SHMAT    19
#define SYS_SHMDT    20
#define SYS_SHMCTL   21
#define SYS_FORK     22
#define SYS_WAIT     23
#define SYS_EXECVE   24
#define SYS_TRUNCATE 25
#define SYS_SOCKET   26
#define SYS_CONNECT  27
#define SYS_SEND     28
#define SYS_RECV     29
#define SYS_DNS      30

#define SYS_OPEN_CREAT 1

#endif
