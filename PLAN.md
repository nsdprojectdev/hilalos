# HILALOS MASTER PLAN
Version: 0.1
Status: Design Phase

====================================================
MISSION
====================================================

HilalOS is a modern operating system with its own kernel that uses
low RAM, consumes low CPU, is fully modular, fast, secure, and
self-contained.

Core principle:

"Only the code that is needed runs."

====================================================
GOALS
====================================================

• Own Kernel
• Own Shell
• Own File System
• Own GUI
• Boot from USB
• SSD/HDD Installation
• Modular Architecture
• Low RAM Usage
• Low CPU Usage
• High Security
• Easy to Extend

====================================================
RAM TARGET
====================================================

CLI System
Under 32 MB

GUI System
Under 256 MB

Full Desktop
Under 512 MB

====================================================
PROJECT STRUCTURE
====================================================

/boot
/kernel
/drivers
/filesystem
/shell
/gui
/services
/sdk
/tools
/tests
/docs

====================================================
DEVELOPMENT ORDER
====================================================

PHASE 1
--------

Boot

UEFI
USB Boot
Kernel Loader

Goal:

Booting from USB.

----------------------------------------------------

PHASE 2

Kernel Core

• Scheduler
• Interrupt
• Timer
• Panic

----------------------------------------------------

PHASE 3

Memory Manager

• Physical Memory
• Heap
• Stack
• Paging

----------------------------------------------------

PHASE 4

CLI

Commands

help
clear
echo
version
time
shutdown
reboot

----------------------------------------------------

PHASE 5

Filesystem

Commands

ls
cd
mkdir
touch
cp
mv
rm
pwd

----------------------------------------------------

PHASE 6

Driver Manager

Keyboard
Mouse
USB
SATA
NVMe
GPU
Audio
Network

----------------------------------------------------

PHASE 7

Service Manager

Starts services.

Stops services.

Restarts services.

----------------------------------------------------

PHASE 8

Resource Manager

Tracks RAM, CPU, Disk, GPU, and Network.

Shuts down unused modules.

----------------------------------------------------

PHASE 9

Security

Permission

Sandbox

Isolation

Module Security

----------------------------------------------------

PHASE 10

GUI

Desktop

Taskbar

Window Manager

File Explorer

Settings

Right Click Menu

Copy

Paste

Delete

Rename

====================================================
CLI COMMANDS
====================================================

help

clear

echo

version

cpu

ram

disk

time

ls

cd

pwd

mkdir

touch

cp

mv

rm

cat

shutdown

reboot

====================================================
FIRST BOOT
====================================================

HilalOS Kernel v0.1

CPU ............ OK

RAM ............ OK

Scheduler ...... OK

Shell .......... OK

hilal>

====================================================
CORE PHILOSOPHY
====================================================

No service runs unnecessarily.

No module uses unnecessary RAM.

No module constantly consumes CPU.

Every module loads when needed.

When done, it is removed from RAM.

====================================================
AGENTS
====================================================

01 Kernel Architect

Kernel design

----------------------------

02 Boot Developer

UEFI
Bootloader

----------------------------

03 Kernel Core

Scheduler

Interrupt

Timer

----------------------------

04 Memory Manager

RAM

Paging

Heap

----------------------------

05 Shell Developer

CLI

Command System

----------------------------

06 Filesystem Developer

File System

----------------------------

07 Driver Developer

Hardware Drivers

----------------------------

08 GUI Developer

Desktop

Window

Explorer

----------------------------

09 Security Developer

Permission System

Sandbox

----------------------------

10 Resource Manager

CPU

RAM

Disk

GPU

Optimization

----------------------------

11 Documentation

Documents

API

Diagrams

----------------------------

12 Testing

Boot Test

Kernel Test

RAM Test

Filesystem Test

GUI Test

====================================================
RULES
====================================================

Code will be clean.

Every module will be independent.

Every module will be testable.

Message-based communication will be used.

The kernel will be kept as small as possible.

Performance always comes before new features.

====================================================
LONG-TERM GOALS
====================================================

✓ Own Kernel

✓ Own File System

✓ Own GUI

✓ Own SDK

✓ Own Package Manager

✓ Own Application Store

✓ Own Programming API

✓ Own Graphics Engine

✓ AI-Assisted Resource Management

====================================================
PURPOSE
====================================================

HilalOS's purpose is not to copy Windows or Linux.

The goal is to create a modern operating system that is:

Faster,

Lighter,

Safer,

Smarter,

More modular,

and can be developed for years.

====================================================
DEVELOPMENT STATUS (August 1, 2026)
====================================================

=== PHASE 1 — Boot ===

✅ UEFI Boot — Boot from UEFI via BOOTX64.EFI, GOP framebuffer, GetMemoryMap, ExitBootServices
✅ BIOS Boot — Legacy MBR boot (not yet tested on real hardware)
✅ Kernel Loader — HBO format, kernel loaded at 0x100000, BSS cleared

--------------------------------------------------

=== PHASE 2 — Kernel Core ===

✅ Interrupt — IDT setup, exception handlers (0-31), PIC remap (32-47), __attribute__((interrupt))
✅ Syscall — int 0x80 handler, syscall_frame_t, SYS_EXIT/SYS_WRITE/SYS_GET_TICK
✅ Panic — Panic messages over serial port, register dump, stack dump
✅ Timer — PIT 100Hz, IRQ0 unmask, preemptive switch working
✅ Scheduler — Preemptive multitasking verified. isr_preempt.S RSP drift bug
   fixed: the old code took the ADDRESS of the CPU-pushed RSP slot (assumed
   24B, actually 40B) → iretq returned 16 bytes lower → frame shifted -0x10
   every tick → UD at TICK=318. After the fix frsp stays constant across
   thousands of ticks, 200s+ soak clean (local QEMU + notebook, VGA and
   no-VGA modes).

--------------------------------------------------

=== PHASE 3 — Memory Manager ===

✅ Physical Memory Manager — 256MB bitmap, EFI memory map parsing, usable/reserved marking
✅ Heap Manager — Slab allocator, kmalloc/kfree/kcalloc/krealloc, 8-2048 byte size classes
✅ Paging — 4-level paging, identity map 0-4GB, 2MB pages
✅ Stack — 4KB stack per task, created via task_create/task_go (verified together with preempt)

--------------------------------------------------

=== PHASE 4 — CLI ===

✅ CLI Framework — ser_getc, ser_putc, command parsing, help system
✅ Commands — help, clear, echo, version, time, cpu, memmap, hilalinfo, shutdown, reboot
✅ Interactive Prompt — "hilal> " prompt, line buffering, backspace

--------------------------------------------------

=== PHASE 5 — Filesystem ===

✅ ROMFS — Built-in ROM filesystem, dynamic via kmalloc, VFS integration
✅ VFS — Virtual filesystem abstraction, romfs + disk file listing (6 romfs + 0 disk)
✅ FAT32 (BIOS) — Disk reading via ATA PIO, FAT32 parsing, file listing
✅ FAT32 (UEFI) — AHCI + FAT32 working (3 files); MBR ESP (0xEF) partition
   support added, AHCI command header built QEMU-compatible (Aug 2, see docs/bug_fixes.md)

--------------------------------------------------

=== PHASE 6 — Driver Manager ===

✅ Keyboard — PS/2 keyboard, IRQ1, scancode reading, keyboard buffer
✅ Network (NIC) — e1000e (Intel 82574L, 8086:10D3) found and initialized.
   - BAR0/BAR1 confusion fixed: on a 32-bit BAR device, offset 0x14 (a separate
     register, MSI-X BAR1) was mistaken for "upper half of BAR0" → non-canonical
     address → #GP→triple fault (reset loop in -vga none mode). Fix: BAR type
     check (lo>>1 & 3) + vendor/IO-space/canonical validation.
   - Enumeration fixed: (cid & 0x800000) was actually a device ID bit; bus end
     is now determined only by an empty slot (0xFFFFFFFF) → NIC found at 00:02
     in VGA mode, 00:01 in no-VGA mode.
   - Packet I/O (TX/RX) not yet implemented.
✅ IDE/ATA — PIO mode, works with FAT32 (BIOS)
⚠️ AHCI — SATA controller driver, init [ok] in QEMU, data path not tested
⚠️ NVMe — NVMe SSD driver, init [ok] in QEMU, functionality not tested
⚠️ USB — UHCI controller driver, init [ok] in QEMU, functionality not tested
⚠️ Mouse — PS/2 mouse, IRQ12, PIC-masked due to #GP history; not retested after preempt fix
❌ GPU — Not yet implemented (only GOP framebuffer)
❌ Audio — Not yet implemented

--------------------------------------------------

=== PHASE 7 — Service Manager ===

✅ Service Framework — service_init, service_register, service_start, service_stop
✅ Demo/Worker Tasks — demo counter, worker IPC task, service-based creation (active at boot)

--------------------------------------------------

=== PHASE 8 — Resource Manager ===

⚠️ Code exists but not tested

--------------------------------------------------

=== PHASE 9 — Security ===

⚠️ Code exists but not tested

--------------------------------------------------

=== PHASE 10 — GUI ===

⚠️ gui.c + cmd_gui exist (initial work on framebuffer), no desktop/WM

====================================================
KNOWN ISSUES AND OPEN BUGS
====================================================

## 🔴 Critical (Blocker)
- (None — FAT32 UEFI fixed on Aug 2; current open items are listed under "Medium Priority" below)

## 🟡 Medium Priority
- **Mouse IRQ12 #GP history** — PIC-masked; must be retried after the preemptive fix.
- **NIC packet I/O** — Driver loads and finds the hardware, TX/RX not implemented.
- **No multi-function NIC support** — find_nic() only scans function 0; valid until header type (offset 0x0C [23:16] bit 7) is read correctly and a function loop is added.
- **User Mode (Ring 3)** — enter_ring3() exists but is not called, not tested
- **APIC Transition** — PIC (8259) in use, I/O APIC disabled

## 🟢 Low Priority
- **GPU Driver** — Not yet implemented
- **Audio Driver** — Not yet implemented
- **BIOS Boot** — Code exists, not tested on real hardware

## ✅ Criticals resolved in this version
- **Preemptive Multitasking #GP (CS=0/UD)** — isr_preempt.S RSP drift fixed; 200s+ soak, frsp constant.
- **NIC BAR0/BAR1 triple fault (-vga none)** — BAR type check + canonical validation.
- **NIC enumeration (00:02 skipped in VGA mode)** — empty-slot termination.
