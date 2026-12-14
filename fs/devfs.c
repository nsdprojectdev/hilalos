#include "devfs.h"
#include "keyboard.h"

extern void ser_putc(char c);
extern volatile u64 tick;

typedef struct {
    const char *name;
    u32 size;
} dev_ent_t;

static const dev_ent_t devs[DEV_COUNT] = {
    { "null",    0 },
    { "zero",    0 },
    { "console", 0 },
    { "tty",     0 },
    { "random",  0 },
    { "kbd",     0 },
};

static int s_strcmp(const char *a, const char *b) {
    while (*a && *b && *a == *b) { a++; b++; }
    return (unsigned char)*a - (unsigned char)*b;
}

int devfs_match(const char *path) {
    if (!path) return -1;
    if (path[0] == '/') path++;
    if (path[0] != 'd' || path[1] != 'e' || path[2] != 'v' || path[3] != '/')
        return -1;
    path += 4;
    for (int i = 0; i < DEV_COUNT; i++)
        if (s_strcmp(path, devs[i].name) == 0) return i;
    return -1;
}

const char *devfs_name(int id) {
    if (id < 0 || id >= DEV_COUNT) return "";
    return devs[id].name;
}

u32 devfs_size(int id) {
    (void)id;
    return 0;
}

/* Device node permissions for the v0.1 security model.  The system
 * console and keyboard are root-only; the null/zero/random/tty nodes are
 * world read/write like their Unix counterparts. */
u32 devfs_mode(int id) {
    if (id == DEV_CONSOLE || id == DEV_KBD) return 0600;
    return 0666;
}

static u32 rng_state;

static u32 dev_random(void) {
    if (!rng_state) rng_state = (u32)tick ^ 0x9E3779B9u;
    rng_state ^= rng_state << 13;
    rng_state ^= rng_state >> 17;
    rng_state ^= rng_state << 5;
    return rng_state;
}

int devfs_read(int id, u8 *buf, u32 offset, u32 size) {
    (void)offset;
    switch (id) {
    case DEV_NULL:
        return 0;
    case DEV_ZERO:
        for (u32 i = 0; i < size; i++) buf[i] = 0;
        return (int)size;
    case DEV_RANDOM: {
        u32 n = 0;
        while (n < size) {
            u32 r = dev_random();
            for (int i = 0; i < 4 && n < size; i++) buf[n++] = (u8)(r >> (i * 8));
        }
        return (int)size;
    }
    case DEV_CONSOLE:
    case DEV_TTY:
    case DEV_KBD: {
        u32 n = 0;
        while (n < size && keyboard_hasc()) {
            buf[n++] = (u8)keyboard_getc();
        }
        return (int)n;
    }
    default:
        return -1;
    }
}

int devfs_write(int id, const u8 *buf, u32 offset, u32 size) {
    (void)offset;
    switch (id) {
    case DEV_NULL:
    case DEV_ZERO:
    case DEV_RANDOM:
        return (int)size;
    case DEV_CONSOLE:
    case DEV_TTY:
        for (u32 i = 0; i < size; i++) ser_putc((char)buf[i]);
        return (int)size;
    case DEV_KBD:
        return -1;
    default:
        return -1;
    }
}
