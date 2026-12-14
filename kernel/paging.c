#include "paging.h"
#include "io.h"
#include "pmm.h"

#define PML4_ADDR 0x300000ULL
#define PDP_ADDR  0x301000ULL
#define PD0_ADDR  0x302000ULL
#define PD1_ADDR  0x303000ULL
#define PD2_ADDR  0x304000ULL
#define PD3_ADDR  0x305000ULL

/* PML4 currently used for user mappings.  Defaults to the master
 * tables; each user process gets its own (paging_user_pml4_new)
 * whose user half is private and whose kernel half mirrors the
 * master, so the kernel keeps running under any process CR3. */
static u64 user_pml4 = PML4_ADDR;

#define PD_ENTRIES 512

static u64 pt_phys_for_virt(u64 virt) {
    u64 pdp_idx  = (virt >> 30) & 0x1FF;
    u64 pd_idx   = (virt >> 21) & 0x1FF;
    u64 pml4_i   = (virt >> 39) & 0x1FF;
    volatile u64 *pml4 = (volatile u64*)user_pml4;
    u64 pml4e = pml4[pml4_i];
    if (!(pml4e & PAGE_P)) return 0;
    volatile u64 *pdp = (volatile u64*)(pml4e & 0xFFFFFFFFFFFFF000ULL);
    u64 pdpe = pdp[pdp_idx];
    if (!(pdpe & PAGE_P)) {
        u64 pd_addr = pmm_alloc();
        if (!pd_addr) return 0;
        volatile u64 *pd = (volatile u64*)pd_addr;
        for (int i = 0; i < 512; i++) pd[i] = 0;
        pdp[pdp_idx] = pd_addr | PAGE_P | PAGE_RW | PAGE_US;
        pdpe = pdp[pdp_idx];
    }
    volatile u64 *pd = (volatile u64*)(pdpe & 0xFFFFFFFFFFFFF000ULL);
    u64 pde = pd[pd_idx];
    if (!(pde & PAGE_P)) return 0;

    if (pde & PAGE_PS) {
        u64 pt_addr = pmm_alloc();
        if (!pt_addr) return 0;
        u64 *pt = (u64*)pt_addr;
        u64 base = pde & 0xFFFFFFE00000ULL;
        /* Identity pages stay supervisor-only; user pages are installed
         * explicitly by paging_map_user_page(). */
        for (int i = 0; i < 512; i++)
            pt[i] = (base + i * 0x1000ULL) | (pde & (PAGE_P | PAGE_RW | 0x100));
        pd[pd_idx] = pt_addr | PAGE_P | PAGE_RW | PAGE_US;
        pdp[pdp_idx] |= PAGE_US;
        pml4[pml4_i] |= PAGE_US;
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

u64 paging_user_phys(u64 virt) {
    u64 pml4_i = (virt >> 39) & 0x1FF;
    u64 pdp_i  = (virt >> 30) & 0x1FF;
    u64 pd_i   = (virt >> 21) & 0x1FF;
    u64 pt_i   = (virt >> 12) & 0x1FF;
    volatile u64 *pml4 = (volatile u64*)user_pml4;
    u64 pml4e = pml4[pml4_i];
    if (!(pml4e & PAGE_P) || !(pml4e & PAGE_US)) return 0;
    volatile u64 *pdp = (u64*)(pml4e & 0xFFFFFFFFFFFFF000ULL);
    u64 pdpe = pdp[pdp_i];
    if (!(pdpe & PAGE_P) || !(pdpe & PAGE_US)) return 0;
    volatile u64 *pd = (u64*)(pdpe & 0xFFFFFFFFFFFFF000ULL);
    u64 pde = pd[pd_i];
    if (!(pde & PAGE_P) || !(pde & PAGE_US)) return 0;
    if (pde & PAGE_PS) {
        u64 base = pde & 0xFFFFFFFFFFE00000ULL;
        return base + (virt & 0x1FFFFFULL);
    }
    volatile u64 *pt = (u64*)(pde & 0xFFFFFFFFFFFFF000ULL);
    u64 pte = pt[pt_i];
    if (!(pte & PAGE_P) || !(pte & PAGE_US)) return 0;
    return pte & 0xFFFFFFFFFFFFF000ULL;
}

u64 paging_unmap_page(u64 virt) {
    u64 pt_idx = (virt >> 12) & 0x1FF;
    u64 pt_addr = pt_phys_for_virt(virt);
    if (!pt_addr) return 0;

    u64 *pt = (u64*)pt_addr;
    u64 old = pt[pt_idx];
    pt[pt_idx] = 0;
    __asm__ volatile("invlpg (%0)" : : "r"(virt) : "memory");
    if ((old & PAGE_P) && !(old & PAGE_PS)) return old & 0xFFFFFFFFFFFFF000ULL;
    return 0;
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

u64 paging_pml4_phys(void) {
    return PML4_ADDR;
}

void paging_set_user_pml4(u64 pml4) { user_pml4 = pml4; }
u64 paging_user_pml4(void) { return user_pml4; }

/* Fresh per-process PML4: kernel half (entries 256..511) copied from
 * the master, entry 0 -> private PDP whose first four PDs are copies
 * of the master's identity PDs (2 MB pages preserved; splits during
 * user mapping then stay private to this process). */
u64 paging_user_pml4_new(void) {
    u64 pml4 = pmm_alloc();
    if (!pml4) return 0;
    volatile u64 *npml4 = (volatile u64*)pml4;
    volatile u64 *mpml4 = (volatile u64*)PML4_ADDR;
    for (int i = 0; i < 512; i++) npml4[i] = 0;
    for (int i = 256; i < 512; i++) npml4[i] = mpml4[i];

    u64 pdp = pmm_alloc();
    if (!pdp) { pmm_free(pml4); return 0; }
    volatile u64 *npdp = (volatile u64*)pdp;
    for (int i = 0; i < 512; i++) npdp[i] = 0;

    u64 pds[4];
    int got = 0;
    for (int i = 0; i < 4; i++) {
        u64 pd = pmm_alloc();
        if (!pd) break;
        volatile u64 *npd = (volatile u64*)pd;
        volatile u64 *mpd = (volatile u64*)(PD0_ADDR + (u64)i * 0x1000ULL);
        for (int k = 0; k < 512; k++) npd[k] = mpd[k];
        pds[got++] = pd;
        npdp[i] = pd | PAGE_P | PAGE_RW | PAGE_US;
    }
    if (got < 4) {
        for (int i = 0; i < got; i++) pmm_free(pds[i]);
        pmm_free(pdp);
        pmm_free(pml4);
        return 0;
    }
    npml4[0] = pdp | PAGE_P | PAGE_RW | PAGE_US;
    return pml4;
}

/* Free a per-process PML4 from paging_user_pml4_new: user data pages
 * (US entries), split PT pages, copied PD pages, PDP and PML4.
 * Identity supervisor entries inside split PTs are not freed. */
void paging_user_pml4_free(u64 pml4) {
    if (!pml4 || pml4 == PML4_ADDR) return;
    volatile u64 *pml4t = (volatile u64*)pml4;
    u64 pdpe0 = pml4t[0];
    if (pdpe0 & PAGE_P) {
        volatile u64 *pdp = (volatile u64*)(pdpe0 & 0xFFFFFFFFFFFFF000ULL);
        for (int i = 0; i < 512; i++) {
            u64 pdpe = pdp[i];
            if (!(pdpe & PAGE_P)) continue;
            u64 pd_addr = pdpe & 0xFFFFFFFFFFFFF000ULL;
            volatile u64 *pd = (volatile u64*)pd_addr;
            for (int j = 0; j < 512; j++) {
                u64 pde = pd[j];
                if (!(pde & PAGE_P) || (pde & PAGE_PS)) continue;
                u64 pt_addr = pde & 0xFFFFFFFFFFFFF000ULL;
                volatile u64 *pt = (volatile u64*)pt_addr;
                for (int k = 0; k < 512; k++) {
                    u64 pte = pt[k];
                    if ((pte & PAGE_P) && (pte & PAGE_US))
                        pmm_free(pte & 0xFFFFFFFFFFFFF000ULL);
                }
                pmm_free(pt_addr);
            }
            pmm_free(pd_addr);
        }
        pmm_free(pdpe0 & 0xFFFFFFFFFFFFF000ULL);
    }
    pmm_free(pml4);
}

/* Deep-copy a user PML4 (entry 0 subtree; user VA < 4 GB in our
 * layout): PD/PT pages are duplicated and user data pages are
 * copied, except VAs where is_shared(va) is true (shm regions),
 * whose entries are shared verbatim.  Supervisor identity entries
 * (split 2 MB pages) are copied verbatim.  On allocation failure
 * the partial copy is freed and 0 returned. */
u64 paging_user_pml4_clone(u64 src, int (*is_shared)(u64 va)) {
    u64 dst = paging_user_pml4_new();
    if (!dst) return 0;
    volatile u64 *spml4 = (volatile u64*)src;
    volatile u64 *dpml4 = (volatile u64*)dst;
    u64 spdp_phys = spml4[0] & 0xFFFFFFFFFFFFF000ULL;
    volatile u64 *spdp = (volatile u64*)spdp_phys;
    volatile u64 *dpdp = (volatile u64*)(dpml4[0] & 0xFFFFFFFFFFFFF000ULL);
    (void)spdp;

    /* Clone PDP entries 0..3 (VA < 4 GB covers all our user ranges:
     * ELF at 0x400000, heap/mmap < 0x70000000 in entry 0, stack at
     * 0x70000000 in entry 1).  Each present PD subtree is cloned;
     * absent entries keep the fresh identity copies from _new. */
    for (int pi = 0; pi < 4; pi++) {
        if (!(spdp[pi] & PAGE_P)) continue;
        u64 spd_phys = spdp[pi] & 0xFFFFFFFFFFFFF000ULL;
        volatile u64 *spd = (volatile u64*)spd_phys;
        u64 dpd_phys = dpdp[pi] & 0xFFFFFFFFFFFFF000ULL;
        volatile u64 *dpd = (volatile u64*)dpd_phys;
        for (int j = 0; j < 512; j++) {
            u64 sde = spd[j];
            if (!(sde & PAGE_P)) { dpd[j] = 0; continue; }
            if (sde & PAGE_PS) { dpd[j] = sde; continue; }
            u64 *spt = (u64*)(sde & 0xFFFFFFFFFFFFF000ULL);
            u64 dpt_phys = pmm_alloc();
            if (!dpt_phys) { paging_user_pml4_free(dst); return 0; }
            volatile u64 *dpt = (volatile u64*)dpt_phys;
            int fail = 0;
            for (int k = 0; k < 512; k++) {
                u64 spte = spt[k];
                if ((spte & PAGE_P) && (spte & PAGE_US)) {
                    u64 va = ((u64)pi << 30) | ((u64)j << 21) | ((u64)k << 12);
                    if (!is_shared || !is_shared(va)) {
                        u64 np = pmm_alloc();
                        if (!np) { fail = 1; break; }
                        u8 *d = (u8*)(unsigned long long)np;
                        u8 *s = (u8*)(unsigned long long)(spte & 0xFFFFFFFFFFFFF000ULL);
                        for (int t = 0; t < 4096; t++) d[t] = s[t];
                        dpt[k] = np | (spte & 0xFFFULL);
                        continue;
                    }
                }
                dpt[k] = spte;
            }
            if (fail) { paging_user_pml4_free(dst); return 0; }
            dpd[j] = dpt_phys | (sde & 0xFFFULL);
        }
    }
    (void)dpml4;
    return dst;
}
