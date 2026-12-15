#include "elf.h"
#include "vfs.h"
#include "pmm.h"
#include "paging.h"

int elf_load(const char *path, u64 *entry_out) {
    u32 size = vfs_size(path);
    if (size == 0) return -1;

    u64 pages = (size + 4095) / 4096;
    u8 *buf = (u8*)pmm_alloc_n(pages);
    if (!buf) return -1;

    if (vfs_read(path, buf, 0, size) < 0) {
        pmm_free_n((u64)buf, pages);
        return -1;
    }

    elf64_hdr_t *hdr = (elf64_hdr_t*)buf;
    if (*(u32*)hdr->ident != ELF_MAGIC || hdr->type != ELF_ET_EXEC) {
        pmm_free_n((u64)buf, pages);
        return -1;
    }

    for (u16 i = 0; i < hdr->phnum; i++) {
        elf64_phdr_t *ph = (elf64_phdr_t*)(buf + hdr->phoff + i * hdr->phentsize);
        if (ph->type != ELF_PT_LOAD) continue;
        if (ph->memsz == 0) continue;

        u64 vaddr = ph->vaddr;
        u64 memsz = ph->memsz;
        u64 filesz = ph->filesz;

        // Mark pages as used in PMM so they won't be reallocated
        pmm_mark_used(vaddr, memsz);

        // Copy segment data from file to virtual address (identity-mapped)
        u8 *src = buf + ph->offset;
        u8 *dst = (u8*)vaddr;
        for (u64 c = 0; c < filesz; c++) dst[c] = src[c];

        // Zero-fill BSS
        for (u64 c = filesz; c < memsz; c++) dst[c] = 0;
    }

    u64 entry = hdr->entry;
    pmm_free_n((u64)buf, pages);

    if (entry_out) *entry_out = entry;
    return 0;
}

/* Ring3 variant: map PT_LOAD segments as user pages at their vaddrs,
 * plus a small user stack. Caller enters via enter_ring3(). */
#define ELF_USER_STACK_BASE 0x70000000ULL
#define ELF_USER_STACK_PAGES 2

int elf_load_user(const char *path, u64 *entry_out, u64 *stack_out) {
    u32 size = vfs_size(path);
    if (size == 0) return -1;
    u64 pages = (size + 4095) / 4096;
    u8 *buf = (u8*)pmm_alloc_n(pages);
    if (!buf) return -1;
    if (vfs_read(path, buf, 0, size) < 0) { pmm_free_n((u64)buf, pages); return -1; }
    elf64_hdr_t *hdr = (elf64_hdr_t*)buf;
    if (*(u32*)hdr->ident != ELF_MAGIC || hdr->type != ELF_ET_EXEC) {
        pmm_free_n((u64)buf, pages); return -1;
    }
    for (u16 i = 0; i < hdr->phnum; i++) {
        elf64_phdr_t *ph = (elf64_phdr_t*)(buf + hdr->phoff + i * hdr->phentsize);
        if (ph->type != ELF_PT_LOAD) continue;
        if (ph->memsz == 0) continue;
        u64 start = ph->vaddr & ~0xFFFULL;
        u64 end = ph->vaddr + ph->memsz;
        for (u64 va = start; va < end; va += 0x1000) {
            u64 phys = pmm_alloc();
            if (!phys) { pmm_free_n((u64)buf, pages); return -1; }
            if (paging_map_user_page(va, phys) != 0) { pmm_free_n((u64)buf, pages); return -1; }
            /* Fill through the physical page: the mapping lives in
             * the process PML4, which is not the active CR3 here. */
            u8 *pg = (u8*)(unsigned long long)phys;
            for (u32 z = 0; z < 4096; z++) pg[z] = 0;
        }
        u8 *src = buf + ph->offset;
        u64 done = 0;
        while (done < ph->filesz) {
            u64 va = ph->vaddr + done;
            u64 phys = paging_user_phys(va);
            if (!phys) { pmm_free_n((u64)buf, pages); return -1; }
            u32 off = (u32)(va & 0xFFFULL);
            u64 chunk = 0x1000ULL - off;
            if (chunk > ph->filesz - done) chunk = ph->filesz - done;
            u8 *dst = (u8*)(unsigned long long)(phys + off);
            for (u64 c = 0; c < chunk; c++) dst[c] = src[done + c];
            done += chunk;
        }
    }
    for (u32 i = 0; i < ELF_USER_STACK_PAGES; i++) {
        u64 phys = pmm_alloc();
        if (!phys) { pmm_free_n((u64)buf, pages); return -1; }
        if (paging_map_user_page(ELF_USER_STACK_BASE + i * 0x1000ULL, phys) != 0) {
            pmm_free_n((u64)buf, pages); return -1;
        }
    }
    if (stack_out) *stack_out = ELF_USER_STACK_BASE + ELF_USER_STACK_PAGES * 0x1000ULL - 16;
    if (entry_out) *entry_out = hdr->entry;
    pmm_free_n((u64)buf, pages);
    return 0;
}

/* Lay out the initial stack frame for a fresh user image:
 *   [rsp] argc, then argv[0..argc-1] pointers, NULL, with the
 *   argument strings packed below the stack top (SysV-style).
 * Writes go through physical pages (the new PML4 is not CR3).
 * stack_top is the VA just above the mapped stack pages. */
static int ustack_put8(u64 va, u8 v) {
    u64 phys = paging_user_phys(va);
    if (!phys) return -1;
    *(volatile u8 *)(unsigned long long)(phys + (va & 0xFFFULL)) = v;
    return 0;
}

static int ustack_put64(u64 va, u64 v) {
    u64 phys = paging_user_phys(va);
    if (!phys) return -1;
    *(volatile u64 *)(unsigned long long)(phys + (va & 0xFFFULL)) = v;
    return 0;
}

int user_setup_argv(u64 stack_top, int argc, const char **argv, u64 *rsp_out) {
    if (argc < 0 || argc > 32 || !rsp_out) return -1;
    u64 limit = stack_top - 4096; /* stay inside the top stack page */
    u64 sp = stack_top;
    u64 ptrs[32];
    for (int i = argc - 1; i >= 0; i--) {
        const char *s = (argv && argv[i]) ? argv[i] : "";
        u32 ln = 0;
        while (s[ln]) ln++;
        sp -= (u64)(ln + 1);
        if (sp < limit) return -1;
        for (u32 k = 0; k <= ln; k++)
            if (ustack_put8(sp + k, (u8)s[k]) < 0) return -1;
        ptrs[i] = sp;
    }
    sp &= ~15ULL;
    sp -= (u64)(argc + 1) * 8;
    if (sp < limit) return -1;
    for (int i = 0; i < argc; i++)
        if (ustack_put64(sp + (u64)i * 8, ptrs[i]) < 0) return -1;
    if (ustack_put64(sp + (u64)argc * 8, 0) < 0) return -1;
    sp -= 8;
    if (ustack_put64(sp, (u64)argc) < 0) return -1;
    *rsp_out = sp;
    return 0;
}
