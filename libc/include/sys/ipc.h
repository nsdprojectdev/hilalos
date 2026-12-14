#ifndef _SYS_IPC_H
#define _SYS_IPC_H

/* HilalOS IPC limits (see include/ipc.h in the kernel). */
#define IPC_MAX_MSG 32

int  pipe(int fds[2]);

int  mq_create(void);
int  mq_send(int id, const void *buf, unsigned int len);
int  mq_recv(int id, void *buf, unsigned int len);
int  mq_destroy(int id);

int  shmget(unsigned int size);
void *shmat(int id);
int  shmdt(void *addr);
int  shmctl(int id);

#endif
