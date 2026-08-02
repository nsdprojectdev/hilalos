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
