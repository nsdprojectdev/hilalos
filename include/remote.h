#ifndef REMOTE_H
#define REMOTE_H

#include "hilalos.h"

#define REMOTE_PORT 50002
#define REMOTE_CAP_MAX 8192

extern u8 remote_cap_on;
extern u8 remote_cap_buf[REMOTE_CAP_MAX];
extern u32 remote_cap_len;

void remote_cap_putc(char c);
void remote_init(void);
int cli_exec(char *line);

#endif
