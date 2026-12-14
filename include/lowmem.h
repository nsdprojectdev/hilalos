#ifndef LOWMEM_H
#define LOWMEM_H

/* Low physical memory (< 1 MB) layout map.
 *
 * Every fixed-address user of the first megabyte is listed here so
 * ranges cannot silently collide (the stage2 "SK" magic used to sit
 * at 0x60000, inside the kernel staging buffer, and corrupted two
 * bytes of every loaded kernel image).  boot/stage2.asm mirrors
 * LOWMEM_STAGE2_MAGIC_ADDR with literals; the boot-time check in
 * pmm_init verifies the magic word is where the header expects it.
 *
 *   0x00000-0x004FF  IVT + BIOS data area
 *   0x00500-0x07FFF  free (kernel canary source is IVT at 0x28!)
 *   0x07000          stage2 boot-counter sector buffer (512 B)
 *   0x08000          stage2 raw E820 capture (24 B x entries)
 *   0x10000          stage2 PM stack top (grows down)
 *   0x40000-0x87E00  kernel staging buffer (575 sectors, stage2)
 *   0x88000          SMP AP trampoline page (SIPI vector 0x88)
 *   0x90000          stage2 SK magic word + PXE flag (+4)
 *   0x9FC00          typical EBDA location (1 KB at top of mem)
 *   0xA0000          VGA aperture
 *
 * The staging buffer is only live during boot (before the kernel's
 * own page tables take over); the trampoline page is copied at
 * smp bring-up time and the magic is consumed during boot, but the
 * ranges are kept disjoint regardless of order.  Both pages are
 * reserved in the PMM so the allocator never hands them out. */

#define LOWMEM_KERNEL_STAGING_BASE 0x40000ULL
#define LOWMEM_KERNEL_STAGING_SECTORS 575
#define LOWMEM_KERNEL_STAGING_END \
    (LOWMEM_KERNEL_STAGING_BASE + LOWMEM_KERNEL_STAGING_SECTORS * 512ULL)

#define LOWMEM_SMP_TRAMPOLINE_ADDR 0x88000ULL
#define LOWMEM_SMP_TRAMPOLINE_VEC  0x88

#define LOWMEM_STAGE2_MAGIC_ADDR   0x90000ULL
#define LOWMEM_STAGE2_MAGIC_WORD   0x4B53u
#define LOWMEM_PXE_FLAG_ADDR       (LOWMEM_STAGE2_MAGIC_ADDR + 4)
#define LOWMEM_PXE_FLAG_WORD       0x5245u

#define LOWMEM_EBDA_TYPICAL        0x9FC00ULL

/* Fixed kernel page tables (paging.c PML4_ADDR = 0x300000, 6 pages). */
#define LOWMEM_PAGE_TABLES_BASE    0x300000ULL
#define LOWMEM_PAGE_TABLES_END     0x306000ULL

_Static_assert(LOWMEM_KERNEL_STAGING_END <= LOWMEM_SMP_TRAMPOLINE_ADDR,
               "kernel staging overlaps SMP trampoline page");
_Static_assert(LOWMEM_SMP_TRAMPOLINE_ADDR + 0x1000 <= LOWMEM_STAGE2_MAGIC_ADDR,
               "SMP trampoline overlaps stage2 magic page");
_Static_assert(LOWMEM_STAGE2_MAGIC_ADDR + 0x1000 <= LOWMEM_EBDA_TYPICAL,
               "stage2 magic page reaches EBDA");
_Static_assert((LOWMEM_SMP_TRAMPOLINE_ADDR & 0xFFFULL) == 0,
               "trampoline must be page aligned");
_Static_assert((LOWMEM_SMP_TRAMPOLINE_ADDR >> 12) == LOWMEM_SMP_TRAMPOLINE_VEC,
               "SIPI vector must equal trampoline page number");
_Static_assert((LOWMEM_STAGE2_MAGIC_ADDR & 0xFFFULL) == 0,
               "magic must be page aligned");

#endif
