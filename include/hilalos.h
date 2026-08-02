#ifndef HILALOS_H
#define HILALOS_H

typedef unsigned char      u8;
typedef unsigned short     u16;
typedef unsigned int       u32;
typedef unsigned long long u64;
typedef signed char        i8;
typedef signed short       i16;
typedef signed int         i32;
typedef signed long long   i64;

#define HBO_MAGIC    0x004F4248
#define HBO_VERSION  1
#define HBO_ARCH_X64 1

#define BIT_MAGIC    0x414C4948
#define BIT_VERSION  1
#define NULL ((void*)0)

#define HME_TYPE_CONVENTIONAL  0
#define HME_TYPE_RESERVED      1
#define HME_TYPE_ACPI_RECLAIM  2
#define HME_TYPE_ACPI_NVS      3
#define HME_TYPE_BOOTLOADER    4
#define HME_TYPE_KERNEL        5
#define HME_TYPE_MODULE        6
#define HME_TYPE_FRAMEBUFFER   7

#pragma pack(push, 1)
typedef struct {
    u32 magic_version;
    u16 arch_flags;
    u16 reserved0;
    u32 entry_offset;
    u32 kernel_size;
    u32 bss_size;
    u32 checksum;
    u64 reserved1;
} hbo_header;
#pragma pack(pop)

typedef struct {
    u64 addr;
    u32 width;
    u32 height;
    u32 pitch;
    u16 bpp;
    u16 format;
} FramebufferInfo;

typedef struct {
    u64 addr;
    u64 size;
    u64 entry_size;
    u64 entry_count;
} MemoryMapInfo;

typedef struct {
    u64 vendor[2];
    u64 features;
    u64 stepping;
} CpuInfo;

typedef struct {
    u64 rsdp;
    u64 madt;
} AcpiInfo;

typedef struct {
    u64 systab;
    u64 runtime;
} BootInfo;

typedef struct {
    u64  magic;
    u64  version;
    FramebufferInfo fb;
    MemoryMapInfo    mmap;
    CpuInfo          cpu;
    AcpiInfo         acpi;
    BootInfo         boot;
    u64              reserved[47];
} bit_table;

typedef struct {
    u64 base;
    u64 size;
    u32 type;
    u32 flags;
    u64 reserved;
} hme_entry;

#endif
