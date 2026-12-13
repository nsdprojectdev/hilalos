#ifndef NVME_H
#define NVME_H

#include "hilalos.h"

int nvme_init(void);
int nvme_count(void);
int nvme_identify(int idx, void *buf);       /* admin Identify controller, 4096 bytes */
int nvme_identify_ns(int idx, u32 nsid, void *buf); /* admin Identify namespace */
int nvme_read(int idx, u32 lba, void *buf, u32 nlb);  /* READ via I/O queue, one or more 512B blocks */

#endif
