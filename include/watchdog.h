#ifndef WATCHDOG_H
#define WATCHDOG_H

#include "hilalos.h"

int wd_init(void);
void wd_stop(void);
void wd_pet(void);
void wd_tick(void);
int wd_status(u16 *tco, u16 *rld, u16 *cnt);
int wd_arm_ticks(u16 ticks);
int wd_hang_arm(u16 ticks);
int wd_test_reset(void);
int wd_rearm(void);
int wd_smi_set(int on);
int wd_active(void);
int wd_reset_armed(void);
u16 wd_tco_base(void);
u32 wd_gcs_base(void);
u32 wd_gcs_value(void);
u32 wd_smi_value(void);
u16 wd_sts1(void);
u16 wd_sts2(void);
u16 wd_tmr_init(void);
u16 wd_tco2cnt(void);
u16 wd_boot_sts1(void);
u16 wd_boot_sts2(void);
u16 wd_boot_tco2(void);
u32 wd_boot_smi(void);
u32 wd_boot_gcs(void);
u8 wd_boot_cf9(void);
u16 wd_boot_tmr(void);
int wd_fullrst_set(int on);
int wd_cf9(void);
void frz_mark(u32 stage);
void frz_flush_if_dirty(void);

#endif
