typedef unsigned char      u8;
typedef unsigned short     u16;
typedef unsigned int       u32;
typedef unsigned long long u64;
typedef u64                EFI_STATUS;
typedef void*              EFI_HANDLE;
typedef void*              EFI_EVENT;
typedef u16                CHAR16;
typedef u64                UINTN;
typedef u64                EFI_PHYSICAL_ADDRESS;

#define NULL ((void*)0)
#define EFI_SUCCESS 0

typedef struct {
    u64 Signature;
    u32 Revision;
    u32 HeaderSize;
    u32 CRC32;
    u32 Reserved;
} EFI_TABLE_HEADER;

typedef struct {
    EFI_TABLE_HEADER Hdr;
    CHAR16 *FirmwareVendor;
    u32 FirmwareRevision;
    EFI_HANDLE ConsoleInHandle;
    void *ConIn;
    EFI_HANDLE ConsoleOutHandle;
    void *ConOut;
    EFI_HANDLE StandardErrorHandle;
    void *StdErr;
    void *RuntimeServices;
    void *BootServices;
    UINTN NumberOfTableEntries;
    void *ConfigurationTable;
} EFI_SYSTEM_TABLE;

typedef struct {
    u32 MaxMode;
    u32 Mode;
    void *Info;
    UINTN SizeOfInfo;
    u64 FrameBufferBase;
    UINTN FrameBufferSize;
} EFI_GRAPHICS_OUTPUT_PROTOCOL_MODE;

typedef struct {
    u64 QueryMode;
    u64 SetMode;
    u64 Blt;
    EFI_GRAPHICS_OUTPUT_PROTOCOL_MODE *Mode;
} EFI_GRAPHICS_OUTPUT_PROTOCOL;

typedef struct {
    u32 Revision;
    EFI_HANDLE ParentHandle;
    EFI_SYSTEM_TABLE *SystemTable;
    EFI_HANDLE DeviceHandle;
    void *FilePath;
    void *Reserved;
    u32 LoadOptionsSize;
    void *LoadOptions;
    void *ImageBase;
    u64 ImageSize;
    u32 ImageCodeType;
    u32 ImageDataType;
    void *Unload;
} EFI_LOADED_IMAGE_PROTOCOL;

typedef struct {
    u64 Revision;
    u64 OpenVolume;
} EFI_SIMPLE_FILE_SYSTEM_PROTOCOL;

typedef struct {
    u64 Revision;
    u64 Open;
    u64 Close;
    u64 Delete;
    u64 Read;
    u64 Write;
    u64 GetPosition;
    u64 SetPosition;
    u64 GetInfo;
    u64 SetInfo;
    u64 Flush;
} EFI_FILE_PROTOCOL;

typedef struct {
    u32 Version;
    u32 HorizontalResolution;
    u32 VerticalResolution;
    u32 PixelFormat;
    u32 PixelsPerScanLine;
} EFI_GRAPHICS_OUTPUT_MODE_INFORMATION;

#pragma pack(push, 1)
typedef struct {
    u8  magic[4];
    u16 version;
    u16 arch;
    u32 flags;
    u32 entry_offset;
    u32 kernel_size;
    u32 bss_size;
    u32 checksum;
    u64 reserved;
} HBO_HEADER;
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
    u64   magic;
    u64   version;
    FramebufferInfo fb;
    MemoryMapInfo    mmap;
    CpuInfo          cpu;
    AcpiInfo         acpi;
    BootInfo         boot;
    u64              reserved[47];
} BIT;

static void print_str(void *conout, CHAR16 *str) {
    void (*output)(void*, CHAR16*) = (void*)(*(u64*)(conout + 0x08));
    output(conout, str);
}

static EFI_STATUS open_protocol(void *boot_services, EFI_HANDLE handle, void *guid, void **protocol) {
    u64 (*func)(EFI_HANDLE, void*, void**, EFI_HANDLE, void*, u32);
    func = (void*)(*(u64*)(boot_services + 0x118));
    return func(handle, guid, protocol, NULL, NULL, 0x01);
}

static EFI_STATUS locate_protocol(void *boot_services, void *guid, void **protocol) {
    u64 (*func)(void*, void*, void**);
    func = (void*)(*(u64*)(boot_services + 0x140));
    return func(guid, NULL, protocol);
}

static u64 file_read(EFI_FILE_PROTOCOL *file, UINTN *size, void *buf) {
    u64 (*func)(EFI_FILE_PROTOCOL*, UINTN*, void*);
    func = (void*)(*(u64*)((u64)file + 32));
    return func(file, size, buf);
}

static u64 file_close(EFI_FILE_PROTOCOL *file) {
    u64 (*func)(EFI_FILE_PROTOCOL*);
    func = (void*)(*(u64*)((u64)file + 16));
    return func(file);
}

static u64 file_open(EFI_FILE_PROTOCOL *dir, EFI_FILE_PROTOCOL **file, CHAR16 *name, u64 mode, u64 attrs) {
    u64 (*func)(EFI_FILE_PROTOCOL*, EFI_FILE_PROTOCOL**, CHAR16*, u64, u64);
    func = (void*)(*(u64*)((u64)dir + 8));
    return func(dir, file, name, mode, attrs);
}

static const u8 loaded_image_guid[16] = {
    0xA1, 0x31, 0x1B, 0x5B, 0x62, 0x95, 0xD2, 0x11,
    0x8E, 0x3F, 0x00, 0xA0, 0xC9, 0x69, 0x72, 0x3B
};

static const u8 fs_guid[16] = {
    0x22, 0x5B, 0x4E, 0x96, 0x59, 0x64, 0xD2, 0x11,
    0x8E, 0x39, 0x00, 0xA0, 0xC9, 0x69, 0x72, 0x3B
};

static const u8 gop_guid[16] = {
    0xDE, 0xA9, 0x42, 0x90, 0xDC, 0x23, 0x38, 0x4A,
    0x96, 0xFB, 0x7A, 0xDE, 0xD0, 0x80, 0x51, 0x6A
};

static const u8 acpi20_guid[16] = {
    0x71, 0xE8, 0x68, 0x88, 0xF1, 0xE4, 0xD3, 0x11,
    0xBC, 0x22, 0x00, 0x80, 0xC7, 0x3C, 0x88, 0x81
};

static const CHAR16 kernel_path[] = { 'h','i','l','a','l','o','s','.','s','y','s',0 };

u64 LoadKernelFromDisk(EFI_HANDLE image_handle, EFI_SYSTEM_TABLE *st) {
    void *boot_services = st->BootServices;
    void *conout = *(void**)((u8*)st + 0x40);
    EFI_LOADED_IMAGE_PROTOCOL *loaded_image = NULL;
    EFI_SIMPLE_FILE_SYSTEM_PROTOCOL *fs = NULL;
    EFI_FILE_PROTOCOL *root = NULL;
    EFI_FILE_PROTOCOL *file = NULL;
    u64 status;

    status = open_protocol(boot_services, image_handle, (void*)loaded_image_guid, (void**)&loaded_image);
    if (status) return status;

    status = open_protocol(boot_services, loaded_image->DeviceHandle, (void*)fs_guid, (void**)&fs);
    if (status) return status;

    u64 (*open_volume)(EFI_SIMPLE_FILE_SYSTEM_PROTOCOL*, EFI_FILE_PROTOCOL**);
    open_volume = (void*)(*(u64*)((u64)fs + 8));
    status = open_volume(fs, &root);
    if (status) return status;

    status = file_open(root, &file, (CHAR16*)kernel_path, 1, 0);
    if (status) {
        print_str(conout, L"File not found\r\n");
        return status;
    }

    HBO_HEADER hbo;
    UINTN fsize = sizeof(hbo);
    status = file_read(file, &fsize, &hbo);
    if (status) { file_close(file); return status; }

    if (hbo.magic[0] != 'H' || hbo.magic[1] != 'B' ||
        hbo.magic[2] != 'O' || hbo.magic[3] != 1) {
        print_str(conout, L"Bad HBO magic\r\n");
        file_close(file);
        return 0x8000000000000001;
    }

    u32 ksize = hbo.kernel_size;
    void *kernel_dest = (void*)0x100000;

    fsize = ksize;
    u64 total_read = 0;
    while (total_read < ksize) {
        UINTN chunk = ksize - total_read;
        status = file_read(file, &chunk, (u8*)kernel_dest + total_read);
        if (status) break;
        if (chunk == 0) break;
        total_read += chunk;
    }

    file_close(file);
    file_close(root);

    if (status) return status;

    u32 bss_sz = hbo.bss_size;
    if (bss_sz > 0) {
        for (u64 i = 0; i < bss_sz; i++)
            ((u8*)kernel_dest)[ksize + i] = 0;
    }

    BIT *bit = (BIT*)0x80000;

    bit->magic = 0x414C4948;
    bit->version = 1;

    void *gop = NULL;
    status = locate_protocol(boot_services, (void*)gop_guid, &gop);
    if (status == 0 && gop) {
        EFI_GRAPHICS_OUTPUT_PROTOCOL *g = (EFI_GRAPHICS_OUTPUT_PROTOCOL*)gop;
        EFI_GRAPHICS_OUTPUT_PROTOCOL_MODE *mode = g->Mode;
        EFI_GRAPHICS_OUTPUT_MODE_INFORMATION *info = (EFI_GRAPHICS_OUTPUT_MODE_INFORMATION*)mode->Info;
        bit->fb.addr  = mode->FrameBufferBase;
        bit->fb.width = info->HorizontalResolution;
        bit->fb.height = info->VerticalResolution;
        bit->fb.pitch = info->PixelsPerScanLine;
        bit->fb.bpp = 32;
        bit->fb.format = 1;
    }

    bit->boot.systab = (u64)st;
    bit->boot.runtime = (u64)st->RuntimeServices;

    {
        u32 a, b, c, d;
        asm volatile("cpuid" : "=a"(a), "=b"(b), "=c"(c), "=d"(d) : "a"(0));
        bit->cpu.vendor[0] = ((u64)d << 32) | b;
        bit->cpu.vendor[1] = c;
    }

    {
        u64 n = st->NumberOfTableEntries;
        u8 *cfg = (u8*)st->ConfigurationTable;
        for (u64 i = 0; i < n; i++) {
            u8 *g = cfg + i * 24;
            int ok = 1;
            for (int j = 0; j < 16; j++) {
                if (g[j] != acpi20_guid[j]) { ok = 0; break; }
            }
            if (ok) {
                bit->acpi.rsdp = *(u64*)(g + 16);
                break;
            }
        }
    }

    return EFI_SUCCESS;
}
