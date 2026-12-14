#include "ipc.h"
#include "pmm.h"

extern volatile u64 tick;

/* ------------------------------------------------------------------ */
/* Pipes                                                               */

typedef struct {
    u8 used;
    u8 read_open;
    u8 write_open;
    u32 head;
    u32 tail;
    u32 count;
    u8 buf[IPC_PIPE_SIZE];
} ipc_pipe_t;

static ipc_pipe_t pipes[IPC_PIPES];

int ipc_pipe_create(void) {
    for (int i = 0; i < IPC_PIPES; i++) {
        if (!pipes[i].used) {
            pipes[i].used = 1;
            pipes[i].read_open = 1;
            pipes[i].write_open = 1;
            pipes[i].head = pipes[i].tail = pipes[i].count = 0;
            return i;
        }
    }
    return -1;
}

int ipc_pipe_write(int id, const u8 *src, u32 len) {
    if (id < 0 || id >= IPC_PIPES || !pipes[id].used) return -1;
    ipc_pipe_t *p = &pipes[id];
    if (!p->read_open || !p->write_open) return -1;
    u32 n = 0;
    while (n < len && p->count < IPC_PIPE_SIZE) {
        p->buf[p->tail] = src[n++];
        p->tail = (p->tail + 1) % IPC_PIPE_SIZE;
        p->count++;
    }
    return (int)n;
}

/* Wait for data / EOF up to IPC_WAIT_TICKS.  Returns 1 if data is
 * available, 0 on EOF/close or timeout. */
static int pipe_wait_data(ipc_pipe_t *p) {
    u64 start = tick;
    while (tick - start < IPC_WAIT_TICKS) {
        if (!p->used) return 0;
        if (p->count) return 1;
        if (!p->write_open) return 0;
        __asm__ volatile("sti; hlt");
    }
    return p->count ? 1 : 0;
}

int ipc_pipe_read(int id, u8 *dst, u32 len) {
    if (id < 0 || id >= IPC_PIPES || !pipes[id].used) return -1;
    ipc_pipe_t *p = &pipes[id];
    if (len == 0) return 0;

    if (p->count == 0) {
        if (!pipe_wait_data(p)) {
            if (!p->write_open) return 0; /* EOF */
            return -1;                    /* timeout / EAGAIN */
        }
    }

    u32 n = 0;
    while (n < len && p->count) {
        dst[n++] = p->buf[p->head];
        p->head = (p->head + 1) % IPC_PIPE_SIZE;
        p->count--;
    }
    return (int)n;
}

void ipc_pipe_close(int id, int write_end) {
    if (id < 0 || id >= IPC_PIPES || !pipes[id].used) return;
    ipc_pipe_t *p = &pipes[id];
    if (write_end) p->write_open = 0;
    else p->read_open = 0;
    if (!p->read_open && !p->write_open) {
        p->used = 0;
        p->count = 0;
        p->head = p->tail = 0;
    }
}

/* ------------------------------------------------------------------ */
/* Message queues                                                      */

typedef struct {
    u32 len;
    u8 data[IPC_MQ_MSG_SIZE];
} ipc_msg_t;

typedef struct {
    u8 used;
    u32 head;
    u32 tail;
    u32 count;
    ipc_msg_t msgs[IPC_MQ_MSGS];
} ipc_mq_t;

static ipc_mq_t mqs[IPC_MQS];

int ipc_mq_create(void) {
    for (int i = 0; i < IPC_MQS; i++) {
        if (!mqs[i].used) {
            mqs[i].used = 1;
            mqs[i].head = mqs[i].tail = mqs[i].count = 0;
            return i;
        }
    }
    return -1;
}

int ipc_mq_send(int id, const u8 *src, u32 len) {
    if (id < 0 || id >= IPC_MQS || !mqs[id].used) return -1;
    if (len > IPC_MQ_MSG_SIZE) return -1;
    ipc_mq_t *q = &mqs[id];
    if (q->count >= IPC_MQ_MSGS) return -1;
    ipc_msg_t *m = &q->msgs[q->tail];
    m->len = len;
    for (u32 i = 0; i < len; i++) m->data[i] = src[i];
    q->tail = (q->tail + 1) % IPC_MQ_MSGS;
    q->count++;
    return 0;
}

int ipc_mq_recv(int id, u8 *dst, u32 len) {
    if (id < 0 || id >= IPC_MQS || !mqs[id].used) return -1;
    ipc_mq_t *q = &mqs[id];
    u64 start = tick;
    while (!q->count && tick - start < IPC_WAIT_TICKS) {
        __asm__ volatile("sti; hlt");
    }
    if (!q->count) return -1;
    ipc_msg_t *m = &q->msgs[q->head];
    u32 n = m->len < len ? m->len : len;
    for (u32 i = 0; i < n; i++) dst[i] = m->data[i];
    q->head = (q->head + 1) % IPC_MQ_MSGS;
    q->count--;
    return (int)m->len;
}

void ipc_mq_destroy(int id) {
    if (id < 0 || id >= IPC_MQS) return;
    mqs[id].used = 0;
    mqs[id].head = mqs[id].tail = mqs[id].count = 0;
}

/* ------------------------------------------------------------------ */
/* Shared memory                                                       */

typedef struct {
    u8 used;
    u32 pages;
    u64 phys[IPC_SHM_PAGES];
} ipc_shm_t;

static ipc_shm_t shms[IPC_SHMS];

int ipc_shm_create(u32 size) {
    if (size == 0) return -1;
    u32 pages = (size + 0xFFF) / 0x1000;
    if (pages == 0 || pages > IPC_SHM_PAGES) return -1;
    for (int i = 0; i < IPC_SHMS; i++) {
        if (!shms[i].used) {
            shms[i].used = 1;
            shms[i].pages = pages;
            for (u32 p = 0; p < IPC_SHM_PAGES; p++) shms[i].phys[p] = 0;
            return i;
        }
    }
    return -1;
}

int ipc_shm_size(int id) {
    if (id < 0 || id >= IPC_SHMS || !shms[id].used) return 0;
    return (int)(shms[id].pages * 0x1000);
}

u64 ipc_shm_phys(int id, u32 page) {
    if (id < 0 || id >= IPC_SHMS || !shms[id].used) return 0;
    ipc_shm_t *s = &shms[id];
    if (page >= s->pages) return 0;
    if (!s->phys[page]) {
        u64 p = pmm_alloc();
        if (!p) return 0;
        u8 *pg = (u8 *)(unsigned long long)p;
        for (u32 i = 0; i < 0x1000; i++) pg[i] = 0;
        s->phys[page] = p;
    }
    return s->phys[page];
}

void ipc_shm_destroy(int id) {
    if (id < 0 || id >= IPC_SHMS) return;
    ipc_shm_t *s = &shms[id];
    if (!s->used) return;
    for (u32 p = 0; p < IPC_SHM_PAGES; p++) {
        if (s->phys[p]) {
            pmm_free(s->phys[p]);
            s->phys[p] = 0;
        }
    }
    s->used = 0;
    s->pages = 0;
}

/* Drop all IPC objects owned by the previous ring3 program. */
void ipc_reset(void) {
    for (int i = 0; i < IPC_PIPES; i++) {
        pipes[i].used = 0;
        pipes[i].read_open = pipes[i].write_open = 0;
        pipes[i].head = pipes[i].tail = pipes[i].count = 0;
    }
    for (int i = 0; i < IPC_MQS; i++) {
        mqs[i].used = 0;
        mqs[i].head = mqs[i].tail = mqs[i].count = 0;
    }
    for (int i = 0; i < IPC_SHMS; i++)
        ipc_shm_destroy(i);
}
