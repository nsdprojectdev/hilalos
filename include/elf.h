#ifndef ELF_H
#define ELF_H

#include "hilalos.h"

typedef struct {
    u8  ident[16];
    u16 type;
    u16 machine;
    u32 version;
    u64 entry;
    u64 phoff;
    u64 shoff;
    u32 flags;
    u16 ehsize;
    u16 phentsize;
    u16 phnum;
    u16 shentsize;
    u16 shnum;
    u16 shstrndx;
} __attribute__((packed)) elf64_hdr_t;

typedef struct {
    u32 type;
    u32 flags;
    u64 offset;
    u64 vaddr;
    u64 paddr;
    u64 filesz;
    u64 memsz;
    u64 align;
} __attribute__((packed)) elf64_phdr_t;

#define ELF_MAGIC      0x464C457F
#define ELF_ET_EXEC    2
#define ELF_PT_LOAD    1

int elf_load(const char *path, u64 *entry_out);
int elf_load_user(const char *path, u64 *entry_out, u64 *stack_out);
int user_setup_argv(u64 stack_top, int argc, const char **argv, u64 *rsp_out);

#endif
