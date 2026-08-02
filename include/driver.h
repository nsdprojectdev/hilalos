#ifndef DRIVER_H
#define DRIVER_H

#include "hilalos.h"

#define DRIVER_MAX 16

typedef struct {
    const char *name;
    const char *desc;
    int (*init)(void);
    void (*deinit)(void);
    int loaded;
} driver_t;

void drivers_init(void);
int driver_register(driver_t *d);
int driver_unregister(const char *name);
int driver_load(const char *name);
int driver_unload(const char *name);
driver_t *driver_find(const char *name);
int driver_list(driver_t **buf, int max);

#endif
