# HilalOS

HilalOS is a completely original x86_64 operating system
built from scratch with no external kernel code.

## Features
- UEFI boot (OVMF)
- GOP framebuffer
- Physical memory management
- IDT + exception handlers
- PIC/PIT timer
- 4GB identity paging
- Slab kernel heap allocator
- Cooperative multitasking
- IPC message queues
- Serial CLI
- Built-in ROM filesystem

## Architecture
Bootloader (UEFI) -> HBO payload -> Kernel entry
