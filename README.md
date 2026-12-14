# HilalOS

HilalOS is a modern, low-resource, modular operating system for **x86_64**,
built from scratch with its own kernel, bootloader, shell, file system and
(in progress) GUI.

> Core principle: **"Only the code that is needed runs."**

## Features (implemented)

- **UEFI boot** — custom BOOTX64.EFI loader (no GRUB/EDK2), HBO payload format,
  GOP framebuffer, BIT (Boot Information Table) handoff
- **Kernel core** — IDT, PIC, PIT 100 Hz, preemptive multitasking scheduler,
  syscalls (int 0x80), panic with register/stack dump
- **Memory manager** — bitmap PMM (EFI memory map), slab heap (8-2048 B),
  4-level paging (identity 0-4 GB, 2 MB pages)
- **Filesystem** — ROMFS (built-in) + VFS + FAT32 over ATA PIO **and** AHCI
  (MBR ESP 0xEF and 0x0B/0x0C partitions, GPT ESP GUID), plus HFS with
  full directory trees (`/home/<user>/docs/...`, `mkdir`/`rmdir`, `.`/`..`),
  journaling and CRC32C data blocks; paths are canonicalized in VFS
  with per-directory traversal permission checks
- **Drivers** — PS/2 keyboard/mouse, USB (UHCI), SATA (AHCI), NVMe,
  Intel 82574L NIC (e1000e, init/enumeration)
- **CLI** — `hilal>` prompt: help, clear, echo, version, cpu, ram, memmap,
  hilalinfo, ps, exec, send/recv, ls, cat, shutdown, reboot, ...
- **Network** — Ethernet/ARP/IP/ICMP/UDP/TCP client (single-connection,
  retransmit + ACK tracking), DNS A resolver (`dns` command, hostname
  aware `ping`/`tcpget`), TFTP, remote CLI and telemetry over UDP,
  all verified on the TP over the LAN
- **Services** — service framework with demo/worker tasks
- **Userland** — freestanding C library (`libc/`), SDK/linker script, static
  ELF apps run from HFS via `exec3`, `brk` + demand-paged `mmap`, `/dev`
  device nodes, pipes, message queues and shared memory (IPC), and
  `fork`/`wait`/`execve` process creation
- **Power** — ACPI table parsing, `acpi` info and ACPI S5 `poweroff`
  (QEMU-tested; not used on the TP)
- **Security** — uid/gid console sessions (`login`, `logout`, `whoami`),
  POSIX owner/group/other checks on VFS reads, writes and `exec3`, and
  HFS `chmod`/`chown`. Each user gets a private home directory
  (`/root`, `/home/<name>`, mode 0700) and lands there on login.
  Demo accounts are compiled in:
  `root/hilal` (uid 0), `nsd/nsd` (1000), `guest/guest` (1001)
- **SMP** — ACPI MADT CPU discovery, INIT-SIPI-SIPI AP bring-up with
  per-CPU stacks/IDT, IPI round-trip via `smp` / `smp ping`
  (v0.1: APs idle; the scheduler is still single-CPU. On the TP the
  second core is disabled in BIOS — CPUID reports NCID=0 and no
  APIC id answers INIT/SIPI — so bring-up engages on QEMU only)
- **Packages** — `.hlp` archives built on the host with `tools/mkhlp`
  and installed with `pkg install|store|list|remove` (root only).
  Payloads are CRC32C-checked; files land in HFS with the package's
  modes and are tracked in `PKG.DB`, so installs survive reboots

## Variants

| Variant | Build | Drivers | RAM target |
|---------|-------|---------|------------|
| Desktop | `make -f Makefile.desktop` (default) | full (7) | < 256 MB GUI |
| Embedded | `make -f Makefile.minimal` | ATA PIO + keyboard | < 32 MB CLI |

Embedded lives in its own repository: [hilalos-embedded](https://github.com/nsdprojectdev/hilalos-embedded)

## Build

Requirements: gcc (x86_64 cross or native), nasm, mtools, mkfs.fat, python3.

```sh
# 1. Build the native tool first (NEVER reuse the binary from another machine)
cc tools/mkpayload.c -o tools/mkpayload

# 2. Build the kernel
make -C kernel -f Makefile.desktop

# 3. Build the userland libc + SDK apps (optional)
make -C libc
make -C sdk

# 4. Create the bootable FAT32 image (64 MB, UEFI ESP)
tools/mkimg.sh hilalos.img
```

## Test in QEMU (OVMF)

```sh
qemu-system-x86_64 -machine q35 -m 256M -accel tcg \
  -drive if=pflash,format=raw,readonly=on,file=/usr/share/OVMF/OVMF_CODE_4M.fd \
  -drive if=pflash,format=raw,file=OVMF_VARS_4M.fd \
  -drive file=hilalos.img,format=raw \
  -vga none -display none -serial file:boot.txt
```

Expected: 7 drivers `[ok]`, `Disk: device found`, `FAT32: 3 files`,
`VFS: ready (6 romfs + 3 disk)`, then the `hilal>` prompt.

## Documentation

- `PLAN.md` — master plan and development status
- `docs/boot_architecture.md` — boot flow, HBO/BIT/HME specs
- `docs/bug_fixes.md` — bug fix log
- `docs/lessons_learned.md` — lessons learned (LL-0001 ... LL-0014)
- `docs/CHANGELOG.md` — changelog
