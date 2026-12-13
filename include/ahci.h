#ifndef AHCI_H
#define AHCI_H

#include "hilalos.h"

int ahci_init(void);
int ahci_read_sectors(u32 lba, u32 count, u8 *buf);
int ahci_write_sectors(u32 lba, u32 count, const u8 *buf);
int ahci_identify(u16 *out);

#endif
