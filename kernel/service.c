#include "service.h"
#include "task.h"

static service_t g_services[SERVICE_MAX];
static int g_service_count;

static int s_strcmp(const char *a, const char *b) {
    while (*a && *b && *a == *b) { a++; b++; }
    return (unsigned char)*a - (unsigned char)*b;
}
static void s_strcpy(char *d, const char *s) {
    while (*s) *d++ = *s++;
    *d = 0;
}

void service_init(void) {
    g_service_count = 0;
}

int service_register(const char *name, const char *desc, void (*entry)(void)) {
    if (g_service_count >= SERVICE_MAX) return -1;
    if (service_find(name) >= 0) return -1;
    service_t *s = &g_services[g_service_count];
    s_strcpy(s->name, name);
    s->desc = desc;
    s->entry = entry;
    s->state = SERVICE_STOPPED;
    s->pid = 0;
    g_service_count++;
    return 0;
}

int service_start(const char *name) {
    int i = service_find(name);
    if (i < 0) return -1;
    service_t *s = &g_services[i];
    if (s->state != SERVICE_STOPPED) return -1;
    if (!s->entry) return -1;
    task_t *t = task_create(s->entry);
    if (!t) return -1;
    s->pid = t->pid;
    s->state = SERVICE_RUNNING;
    return 0;
}

int service_stop(const char *name) {
    int i = service_find(name);
    if (i < 0) return -1;
    service_t *s = &g_services[i];
    if (s->state != SERVICE_RUNNING) return -1;
    if (s->pid) task_kill(s->pid);
    s->state = SERVICE_STOPPED;
    s->pid = 0;
    return 0;
}

int service_restart(const char *name) {
    service_stop(name);
    return service_start(name);
}

int service_status(const char *name) {
    int i = service_find(name);
    if (i < 0) return -1;
    return g_services[i].state;
}

int service_list(service_t **buf, int max) {
    int n = g_service_count;
    if (n > max) n = max;
    for (int i = 0; i < n; i++) buf[i] = &g_services[i];
    return g_service_count;
}

int service_find(const char *name) {
    for (int i = 0; i < g_service_count; i++) {
        if (s_strcmp(name, g_services[i].name) == 0)
            return i;
    }
    return -1;
}
