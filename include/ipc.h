#ifndef IPC_H
#define IPC_H

#include "hilalos.h"

/* Pipes */
#define IPC_PIPES       8
#define IPC_PIPE_SIZE   4096
#define IPC_WAIT_TICKS  100   /* 1 s at 100 Hz */

/* Message queues */
#define IPC_MQS         8
#define IPC_MQ_MSGS     32
#define IPC_MQ_MSG_SIZE 32

/* Shared memory */
#define IPC_SHMS        8
#define IPC_SHM_PAGES   64

int  ipc_pipe_create(void);
int  ipc_pipe_write(int id, const u8 *src, u32 len);
int  ipc_pipe_read(int id, u8 *dst, u32 len);
void ipc_pipe_close(int id, int write_end);

int  ipc_mq_create(void);
int  ipc_mq_send(int id, const u8 *src, u32 len);
int  ipc_mq_recv(int id, u8 *dst, u32 len);
void ipc_mq_destroy(int id);

int  ipc_shm_create(u32 size);
int  ipc_shm_size(int id);
u64  ipc_shm_phys(int id, u32 page);
void ipc_shm_destroy(int id);

void ipc_reset(void);

#endif
