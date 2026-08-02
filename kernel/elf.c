#include "elf.h"
#include "vfs.h"
#include "pmm.h"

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
