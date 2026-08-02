# HILALOS BOOT ARCHITECTURE
## Phase 1 - Boot

================================================================================
## HILALOS STANDARD NAMING
================================================================================

HBO  → Hilal Binary Object  (kernel and modules)
BIT  → Boot Information Table
HPM  → Hilal Package Module
HFS  → Hilal File System
HSM  → Hilal Service Manager
HME  → Hilal Memory Entry (memory map entry)

================================================================================
## ARCHITECTURE DECISIONS
================================================================================

### 1. Boot Method: UEFI
Why UEFI?
- Standard on modern hardware
- GPT support (2TB+ disks)
- Secure Boot support (future)
- Native graphics via Graphics Output Protocol (GOP)
- Much cleaner API than legacy BIOS

Non-negotiable: UEFI, hardware requirement.
Alternative: None. Modern x86_64 systems require UEFI.

### 2. Bootloader Language: C + Assembly
- Assembly: PE32+ header, entry stub
- C: Main bootloader logic
- Microsoft x64 calling convention (UEFI requirement)

### 3. Storage: FAT32 (ESP)
- UEFI requirement: EFI System Partition must be FAT32
- Only for boot files
- Kernel lives on the ESP as /hilalos.sys

### 4. Kernel Format: HBO (Hilal Binary Object)
- Our own format, not ELF/PE
- First version: HBO v1, 32 byte header + raw binary
- Versioned structure allows recognizing older HBOs if the format changes later
- Loaded at a fixed address: 0x100000 (1MB)
- Can be made more flexible with virtual memory later
- Integrity check via checksum

Why don't we use ELF?
- ELF is designed for Unix/Linux
- Requires an ELF loader (unnecessary code)
- ELF has sections like symbol table, section headers that are useless at boot
- HBO: 32 byte header + raw binary
- Simpler, faster, safer

### 5. BIT (Boot Information Table)
Extensible structure for passing info from bootloader to kernel:
- RAM map (HME array)
- Framebuffer (GOP) info
- Screen resolution
- CPU features
- ACPI tables (RSDP)
- UEFI Runtime Services addresses
- Boot time
- Loaded modules
- Command line parameters

================================================================================
## BOOT FLOW
================================================================================

UEFI Firmware
    |
    v
EFI/BOOT/BOOTX64.EFI (bootloader)
    |
    v
UEFI Boot Services Initialize
    |
    v
Locate GOP (Graphics Output Protocol)
    |
    v
Find hilalos.sys on ESP
    |
    v
Validate HBO header (magic, version, checksum)
    |
    v
Load kernel to 0x100000
    |
    v
Build BIT (Boot Information Table)
    |
    v
ExitBootServices()
    |
    v
Jump to kernel entry point (via BIT->entry_point)
    |
    v
HilalOS Kernel

================================================================================
## RISKS
================================================================================

1. Different UEFI firmwares may behave differently
   - Solution: Test on QEMU (OVMF) + VirtualBox + real hardware

2. PE32+ format requires the Windows PE spec
   - Producing PE from a non-Microsoft source needs care
   - Solution: PE header will be built manually with the mkpe32 tool

3. After ExitBootServices() only the kernel runs
   - UEFI runtime services are accessed only through BIT
   - The kernel must manage all hardware itself

4. Firmware differences on USB boot
   - Solution: Test with USB emulation in QEMU

================================================================================
## ADVANTAGES
================================================================================

1. No GRUB/Limine/EDK2/gnu-efi dependency
2. HBO format is entirely ours, versioned
3. Boot time is very short (ms level)
4. Bootloader binary < 50KB
5. Every byte is under our control
6. No external source security vulnerability risk
7. Rich info transfer to kernel via BIT

================================================================================
## DISADVANTAGES
================================================================================

1. Managing PE32+ format manually is time-consuming
2. Compatibility issues possible with different UEFI firmwares
3. ACPI tables must be found manually
4. Additional work needed for Secure Boot

================================================================================
## MEMORY LAYOUT (After Boot)
================================================================================

0x00000000 - 0x00001000 : Reserved (IVT, BDA)
0x00001000 - 0x00080000 : Bootloader Stack
0x00080000 - 0x000F0000 : BIT + Memory Map
0x000F0000 - 0x00100000 : Reserved (BIOS area)
0x00100000 - 0x0XXXXXXX : Kernel (hilalos.sys)
0x0XXXXXXX - 0xFFFFFFFF : Free memory (managed by kernel)

BIT physical address: 0x00080000
Memory map follows BIT

================================================================================
## HBO v1 (Hilal Binary Object) SPECIFICATION
================================================================================

Total header: 32 bytes
Followed by raw binary code.

Offset  Size    Field           Description
------  ----    -----           -----------
 0       3      magic           "HBO" (0x48424F)
 3       1      version         Format version (1 = v1)
 4       1      arch            Architecture (1 = x86_64)
 5       1      flags           Bit flags
                                bit 0: reserved
                                bit 1: reserved
                                bit 2: reserved
                                bit 3: reserved
                                bits 4-7: reserved
 6       2      reserved        Future use (must be 0)
 8       4      entry_offset    Entry point offset from base of kernel
12       4      kernel_size     Total kernel size in bytes (excluding header)
16       4      bss_size        BSS segment size (zero-fill after kernel)
20       4      checksum        XOR checksum over kernel_size bytes of code
24       8      reserved        Future use (must be 0)

Total: 32 bytes

NOTES:
- magic[0..2] = 'H', 'B', 'O' (0x48, 0x42, 0x4F)
- version at byte 3: 0x01 for v1
- arch at byte 4: 0x01 = x86_64
- entry_offset: relative to kernel_base (0x100000 + entry_offset)
- kernel_size: code size after header
- bss_size: zero-fill area right after code in memory
- checksum: XOR of each 4-byte word in the kernel data

================================================================================
## BIT v1 (Boot Information Table) SPECIFICATION
================================================================================

Total: 192 bytes (fixed-size, extensible via reserved fields)

Offset  Size    Field              Description
------  ----    -----              -----------
 0       4      magic              "HILA" (0x48494C41)
 4       4      total_size         Total BIT size in bytes (192 for v1)
 8       4      version            BIT format version (1)
12       4      flags              Bit flags (reserved)
16       8      kernel_base        Physical address where kernel was loaded
24       8      entry_point        Kernel entry point address
32       8      kernel_size        Kernel binary size in bytes
40       8      framebuffer_addr   Physical address of framebuffer
48       4      screen_width       Screen width in pixels
52       4      screen_height      Screen height in pixels
56       4      screen_pitch       Bytes per scan line
60       2      screen_bpp         Bits per pixel
62       2      screen_mode        0 = text, 1 = linear framebuffer
64       8      rsdp               ACPI RSDP table address
72       8      mmap_addr          Physical address of HME array
80       4      mmap_count         Number of HME entries
84       4      mmap_entry_size    Size of each HME entry (32 bytes)
88       8      uefi_systab        UEFI System Table address (or 0)
96       8      uefi_runtime       UEFI Runtime Services address (or 0)
104      8      boot_time          Boot timestamp (nanoseconds since epoch)
112      8      cmdline_addr       Physical address of command line string
120      4      cmdline_len        Length of command line string
124      4      module_count       Number of loaded modules
128      8      modules_addr       Physical address of module list
136      8      cpu_vendor         CPU vendor string address
144      4      cpu_features       CPU feature flags
148      4      cpu_stepping       CPU stepping ID
152      40     reserved           Reserved for future expansion

Total: 192 bytes

NOTES:
- BIT is always at physical address 0x00080000
- BIT is built by bootloader before ExitBootServices()
- The kernel receives BIT address in RDI register
- HME array immediately follows BIT in memory
- Command line string follows HME array
- All addresses are physical addresses

================================================================================
## HME (Hilal Memory Entry) SPECIFICATION
================================================================================

Each entry: 32 bytes

Offset  Size    Field         Description
------  ----    -----         -----------
 0       8      base          Physical base address
 8       8      size          Size in bytes
16       4      type          Memory type:
                               0 = Conventional (free)
                               1 = Reserved
                               2 = ACPI Reclaimable
                               3 = ACPI NVS
                               4 = Bootloader/BIOS
                               5 = Kernel
                               6 = Module
                               7 = Framebuffer
20       4      flags         Attributes (bit flags)
24       8      reserved      Future use

Total: 32 bytes

================================================================================
## FILE STRUCTURE (Phase 1)
================================================================================

/hilal_os/
  boot/
    entry.asm       - Assembly entry stub (UEFI ABI → C)
    boot.c          - Main bootloader
    uefi_types.h    - UEFI type definitions
    boot.ld         - Linker script
    Makefile
  kernel/
    entry.c         - Kernel entry point
    hilalos.h       - HBO, BIT, HME structures
    link.ld         - Kernel linker script
    Makefile
  tools/
    mkpe32.c        - PE32+ producer tool
    mkimg.sh        - Boot image creation script
    mkpayload.c     - HBO packer (binary → HBO)
  docs/
    boot_architecture.md

================================================================================
## TEST PLAN
================================================================================

1. HBO packing test with mkpayload
2. PE32+ bootloader creation test with mkpe32
3. Boot test with QEMU UEFI (OVMF)
4. Kernel writing to screen (framebuffer)
5. Memory map correctly passed to kernel
6. Boot time log
7. Create USB image and boot from it

================================================================================
