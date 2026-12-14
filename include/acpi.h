#ifndef ACPI_H
#define ACPI_H

#include "hilalos.h"

int acpi_init(void);
int acpi_available(void);
u64 acpi_fadt_phys(void);
u64 acpi_rsdp_phys(void);
u64 acpi_dsdt_phys(void);
u64 acpi_find_table(const char *sig);
u64 acpi_pm1a_cnt(void);
u64 acpi_pm1b_cnt(void);
u8  acpi_slp_typa(void);
u8  acpi_slp_typb(void);
int acpi_poweroff(void) __attribute__((noreturn));

#endif
