#ifndef SERVICE_H
#define SERVICE_H

#include "hilalos.h"

#define SERVICE_MAX 16
#define SERVICE_NAME_MAX 32

#define SERVICE_STOPPED 0
#define SERVICE_RUNNING 1

typedef struct {
    char name[SERVICE_NAME_MAX];
    const char *desc;
    void (*entry)(void);
    int state;
    u64 pid;
} service_t;

void service_init(void);
int service_register(const char *name, const char *desc, void (*entry)(void));
int service_start(const char *name);
int service_stop(const char *name);
int service_restart(const char *name);
int service_status(const char *name);
int service_list(service_t **buf, int max);
int service_find(const char *name);

#endif
