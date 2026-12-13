#ifndef ATA_H
#define ATA_H

#include "hilalos.h"

#define ATA_CMD_READ_PIO   0x20
#define ATA_CMD_IDENTIFY   0xEC

#define ATA_STATUS_ERR     0x01
#define ATA_STATUS_DRQ     0x08
#define ATA_STATUS_BSY     0x80

#define ATA_DRIVE_MASTER   0xE0
#define ATA_DRIVE_SLAVE    0xF0

int ata_init(void);
int ata_read_sectors(u32 lba, u32 count, u8 *buf);
int ata_write_sectors(u32 lba, u32 count, const u8 *buf);
int ata_identify(char *model_out, u64 *lba_out);
extern u16 ata_sel_base;
extern u8 ata_sel_drive;

#endif