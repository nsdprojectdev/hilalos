#include "paging.h"
#include "io.h"
#include "pmm.h"

#define PML4_ADDR 0x300000ULL
#define PDP_ADDR  0x301000ULL
#define PD0_ADDR  0x302000ULL
#define PD1_ADDR  0x303000ULL
#define PD2_ADDR  0x304000ULL
#define PD3_ADDR  0x305000ULL

#define PD_ENTRIES 512

static u64 pt_phys_for_virt(u64 virt) {
    u64 pdp_idx  = (virt >> 30) & 0x1FF;
    u64 pd_idx   = (virt >> 21) & 0x1FF;
    u64 *pd = 0;
    if (pdp_idx == 0) pd = (u64*)PD0_ADDR;
    else if (pdp_idx == 1) pd = (u64*)PD1_ADDR;
    else if (pdp_idx == 2) pd = (u64*)PD2_ADDR;
    else if (pdp_idx == 3) pd = (u64*)PD3_ADDR;
    if (!pd) return 0;

    u64 pde = pd[pd_idx];
    if (!(pde & PAGE_P)) return 0;

    if (pde & PAGE_PS) {
        u64 pt_addr = pmm_alloc();
        if (!pt_addr) return 0;
        u64 *pt = (u64*)pt_addr;
        u64 base = pde & 0xFFFFFFE00000ULL;
        for (int i = 0; i < 512; i++)
            pt[i] = (base + i * 0x1000ULL) | (pde & (PAGE_P | PAGE_RW | 0x100));
        pd[pd_idx] = pt_addr | PAGE_P | PAGE_RW | PAGE_US;
        volatile u64 *pdp = (u64*)PDP_ADDR;
        pdp[pdp_idx] |= PAGE_US;
        volatile u64 *pml4 = (u64*)PML4_ADDR;
        pml4[0] |= PAGE_US;
        __asm__ volatile("mov %0, %%cr3" : : "r"(PML4_ADDR) : "memory");
        return pt_addr;
    }

    return pde & 0xFFFFFFFFFFFFF000ULL;
}

int paging_map_user_page(u64 virt, u64 phys) {
    u64 pt_idx = (virt >> 12) & 0x1FF;
    u64 pt_addr = pt_phys_for_virt(virt);
    if (!pt_addr) return -1;

    u64 *pt = (u64*)pt_addr;
    pt[pt_idx] = (phys & 0xFFFFFFFFFFFFF000ULL) | PAGE_P | PAGE_RW | PAGE_US;
    __asm__ volatile("invlpg (%0)" : : "r"(virt) : "memory");
    return 0;
}

void paging_unmap_page(u64 virt) {
    u64 pt_idx = (virt >> 12) & 0x1FF;
    u64 pt_addr = pt_phys_for_virt(virt);
    if (!pt_addr) return;

    u64 *pt = (u64*)pt_addr;
    pt[pt_idx] = 0;
    __asm__ volatile("invlpg (%0)" : : "r"(virt) : "memory");
}

void paging_map_mmio_uc(u64 phys) {
    u64 pdp_idx = (phys >> 30) & 0x1FF;
    u64 pd_idx  = (phys >> 21) & 0x1FF;
    u64 *pd = 0;
    if (pdp_idx == 0) pd = (u64*)PD0_ADDR;
    else if (pdp_idx == 1) pd = (u64*)PD1_ADDR;
    else if (pdp_idx == 2) pd = (u64*)PD2_ADDR;
    else if (pdp_idx == 3) pd = (u64*)PD3_ADDR;
    if (!pd) return;
    u64 pde = pd[pd_idx];
    if (!(pde & PAGE_P) || !(pde & PAGE_PS)) return;
    pd[pd_idx] = pde | 0x08ULL | 0x10ULL;
    __asm__ volatile("invlpg (%0)" : : "r"(phys) : "memory");
}

static void fill_pd(volatile u64 *pd, u64 base, int count) {
    for (int i = 0; i < count && i < 512; i++)
        pd[i] = (base + i * 0x200000ULL) | PAGE_P | PAGE_RW | PAGE_PS;
}

void paging_init(void) {
    /* Chain-load (kexec-style) safety: if CR3 already points at our live
       identity-map tables, rebuilding them in place would destroy the
       very mappings this code runs under (triple fault / #PF in fill).
       The tables match our layout by construction, so skip the rebuild. */
    {
        u64 cur_cr3;
        __asm__ volatile("mov %%cr3, %0" : "=r"(cur_cr3));
        if ((cur_cr3 & ~0xFFFULL) == PML4_ADDR)
            return;
    }
    volatile u64 *pml4 = (u64*)PML4_ADDR;
    volatile u64 *pdp  = (u64*)PDP_ADDR;
    volatile u64 *pd0  = (u64*)PD0_ADDR;
    volatile u64 *pd1  = (u64*)PD1_ADDR;
    volatile u64 *pd2  = (u64*)PD2_ADDR;
    volatile u64 *pd3  = (u64*)PD3_ADDR;

    for (int i = 0; i < 512; i++) { pml4[i] = 0; pdp[i] = 0; }

    fill_pd(pd0, 0x0000000000ULL, 512);
    fill_pd(pd1, 0x40000000ULL, 512);
    fill_pd(pd2, 0x80000000ULL, 512);
    fill_pd(pd3, 0xC0000000ULL, 512);

    pdp[0] = PD0_ADDR | PAGE_P | PAGE_RW;
    pdp[1] = PD1_ADDR | PAGE_P | PAGE_RW;
    pdp[2] = PD2_ADDR | PAGE_P | PAGE_RW;
    pdp[3] = PD3_ADDR | PAGE_P | PAGE_RW;

    pml4[0] = PDP_ADDR | PAGE_P | PAGE_RW;

    __asm__ volatile("mov %0, %%cr3" : : "r"(PML4_ADDR) : "memory");
}
