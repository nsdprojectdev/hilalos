# Bug Fix Log

## BUG: FAT32 (UEFI) disk not found "Disk: device found / FAT32: not found" (FIXED)
- Symptom: Disk detected under AHCI ("Disk: device found") but "FAT32:
  not found" — the partition type in the image was 0xEF (EFI System).
- Root causes (two separate bugs):
  1. fs/fat32.c: the partition search list only contained MBR types 0x0C/0x0B
     (and the GPT ESP GUID); the MBR ESP (0xEF) partition never matched →
     part_lba not found → mount -1.
  2. drivers/ahci.c: the command header (DW0) was built per the hardware spec
     (PRDTL bits 15:0, W bit 16, CFL bits 31:21); QEMU's AHCICmdHdr
     interpretation differs: opts = DW0 bits 15:0 (W bit = bit 6),
     prdtl = DW0 bits 31:16, PRD address always tbl_addr+0x80 (CFL
     not used). With the wrong DW0, QEMU either did no DMA at all or used
     a garbage address.
- Fix:
  - fat32.c: `part_find_by_type(0xEF)` added to the search.
  - ahci.c: `flags = 0x00010000` (opts=0, prdtl=1) for reads,
    `0x00010040` (W=bit6) for writes, `prdbc = batch*512` written.
- Verification (QEMU + OVMF): local desktop "FAT32: 3 files" (VFS: 6 romfs +
  3 disk), local MINIMAL (i440fx + IDE PIO) same, notebook embedded (PIO) and
  desktop (AHCI) same. Verified with QEMU trace: READ DMA 0x25 → populate
  sglist → dma_cb → cmd done; MBR/BPB/root-dir contents correct.
- Checksums (Aug 2): local desktop 0x12E1635B (75,956 B), local MINIMAL
  0xEFCEF418 (64,052 B), notebook desktop 0x25211B25 (72,980 B), notebook
  embedded 0x2D6F1E33 (61,460 B). Sources md5-identical (ahci.c
  bb77477e..., fat32.c 8314cfa5...).
- Note: notebook embedded test must run with -machine pc (i440fx); q35 has
  no PIO controller → MINIMAL reports "Disk: no device" (expected).

## BUG: nic_init BAR0/BAR1 confusion → triple fault (FIXED)
- Symptom: triple fault at Drivers: loading... in -vga none mode, QEMU reset loop.
- Root cause: find_nic() read offset 0x14 (a separate register, MSI-X BAR1)
  as "upper 32 bits of BAR0" even though BAR0 is 32-bit → non-canonical
  address → #GP→#DF→triple fault.
- Fix: check BAR type (lo>>1 & 3) and only read 0x14 on a real 64-bit BAR.
  + vendor ID / IO-space / canonical validation added.
- Verification: 65-70s soak, no panic in both modes (vga/no-vga), real NIC
  (Intel 82574L) found at the correct address.

## BUG: NIC enumeration skipping device in normal VGA mode (FIXED)
- Root cause: the multi-function check in find_nic() (cid & 0x800000) tested
  the wrong bit (actually a device ID bit, not header type) + wrong
  termination logic: single-function device → break, ending the bus scan
  early. In VGA mode the NIC was never scanned (slot 00:02 never visited).
- Fix: bus end is now determined only by an empty slot (config read
  0xFFFFFFFF or vendor 0x0000); continue if not a network class device.
- Verification: NIC (Intel 82574L, 8086:10D3) found at 00:02 in VGA mode,
  00:01 in no-VGA mode, both survived a 65s soak, no panic.
  Checksum: 0xB94F2359.

## KNOWN LIMITATION: no multi-function NIC support
- find_nic() only scans function 0; a NIC on functions 1-7 (multi-function
  device) won't be found. Valid until header type bit 7 of offset 0x0C
  [23:16] is read correctly and a function loop is added.
- Impact: harmless in practice since NICs live on fn0; will be handled as a
  separate improvement later.

## 2026-08-08 — Session: preempt/cli corruption, FAT32 write, USB legacy boot

### BUG: CLI random garbage print + stall (register clobber in resume path) (FIXED)
- Symptom: intermittent "hilal> " prompt printed as `hi\x80\xFE\n\rt\x01\xC3\xBF\r` and CLI appeared stalled.
- Root cause: `kernel/isr_preempt.S` `.restore` popped the task's 15 registers, then
  called the C function `resume_trace` (isr.c) BEFORE `iretq`. The C call clobbered the
  task's caller-saved registers (r9 held the "hilal> " string pointer 0x110515 in rodata).
  r9 became 0x100d59 (code in ser_putc's newline check: `cmp $0x0a,%sil; je +1; ret;
  bf 0d 00 00 00; jmp ser_putc`), so the CLI loop printed code bytes 0x100d5a-0x100d62
  (`80 FE 0A 74 01 C3 BF 0D`) as a string — byte-identical match in the serial dump.
  The "stall" was just the CLI then waiting in keyboard_getc; the system was healthy.
- Fix: `call resume_trace` moved BEFORE the pops. With rsp at frame[0]: flag@120,
  RIP@128, RSP@152. (caller-saved regs are about to be restored by the pops anyway).
- Verification (notebook nsd1@<TAILSCALE-IP>, KVM): 30/30 boots OK, no `\x80\xfe` garbage
  in 30 serial logs, soak tests: 5 min (13/13 echo checks) + 15 min (37/37 checks) OK.
- Note: 1 of 30 earlier boots was a false "stall" — firmware (OVMF/BDS) hadn't booted the
  kernel yet within the 12s deadline (all pmemsave dumps all-zero). stall_hunt.py now
  distinguishes "FIRMWARE stall" (kernel banner not seen) from a real kernel stall.

### BUG: FAT32 fresh-file write never wrote data to disk (FIXED)
- Symptom: `cp commands.txt io1a.txt` said "ok", `ls` showed 686 bytes, but `cat`/`cp`
  read back 0 bytes ("read failed").
- Root cause: `fs/fat32.c` `fat32_write_file_data`: for a new file first_cluster==0 →
  `alloc_cluster()` was called but the result was never assigned to `f->first_cluster`
  (the `if (cluster_count == 0)` branch below is dead: alloc_cluster leaves the FAT entry
  marked 0x0FFFFFFF EOC, so cluster_count==1). Data never hit the disk; the dir entry got
  size=686 but cluster=0 → reads followed a 0-cluster chain → 0 bytes.
- Fix: `f->first_cluster = cluster;` right after `alloc_cluster()` in the fresh-file path.
- Verification (q35 + AHCI in QEMU): `touch`/`cp romfs→fat32`/`cp fat32→fat32`/`cat`
  content byte-identical (686 B commands.txt, 6/6 files in captured logs).
- OPEN: intermittent hang during disk→disk `cp` (~1 in 30 runs; 29 clean). Capture with
  dumps (iohang.py) before closing.

### BUG: Legacy BIOS boot from USB failed — "Boot error" on screen (FIXED, verify on HW)
- Root cause: `boot/stage1.asm` + `boot/stage2.asm` loaded stage2 and the kernel via raw
  ATA PIO (ports 0x1F0/0x1F7). A USB stick is not on the IDE bus → read failed →
  stage1's `disk_err` printed "Boot error". (Also fails on AHCI-mode SATA.)
- Fix: stage1 rewritten to load everything via BIOS Int 13h EDD (AH=42h, up to 3 tries)
  with a CHS fallback (AH=02h + AH=08h geometry): stage2 LBA 1-63 → 0x10000, kernel
  LBA 64-255 → 0x80000; sets "SK" magic at 0x60000. stage2 (pmode_entry) checks the
  magic → `rep movsd` 96KB 0x80000 → 0x100000; ATA PIO path kept as fallback when the
  magic is absent. Layout in mkimg_bios.sh unchanged (partition at LBA 256).
- Also fixed: NASM silently truncated 16-bit mode addresses > 0xFFFF (`mov word
  [0x60000]` became `[0x0]`, `add di,0x10000` became `add di,0x0`) — used `a32`
  prefix / dropped the 64KB-crossing check (buffers are 512-aligned, chunks ≤ 64).
- Status: builds clean (stage1 ~470 B < 446-byte pad OK, verified by disassembly);
  USB image written to notebook /dev/sdd (TransMemory 7.3G, legacy firmware there).
  QEMU+SeaBIOS legacy boot verification in progress on the notebook.

### Test tooling added (/tmp/opencode, run on notebook nsd1 over SSH)
- stall_hunt.py — KVM boot loop, prompt check, pmemsave dumps on stall, firmware-stall filter.
- soak_hunt.py — boots, then `sendkey` types `echo soakcheckN` every 20s; PASS when echoed.
- iotest.py — touch/cp/cat/rm + host-side byte comparison of cat payloads.
- iohang.py — io sequence with hang detection + pmemsave + regs capture.
- probe.py — interactive command probe (ls/disk/nvme) for pc vs q35 machines.
