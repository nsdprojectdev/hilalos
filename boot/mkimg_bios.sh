#!/bin/bash
set -e

OUT="${1:-hilalos_bios.img}"
SIZE_MB=64
SECTORS=$((SIZE_MB * 1024 * 1024 / 512))

# Partition: FAT32 at LBA 256 (after stage1+stage2+kernel space)
PART_LBA=640
PART_SECTORS=$((SECTORS - PART_LBA))

BOOTDIR="$(dirname "$0")"
TOPDIR="$(dirname "$BOOTDIR")"

rm -f "$OUT"

# Create empty image
dd if=/dev/zero of="$OUT" bs=512 count=$SECTORS status=none

# Compile stage1 and stage2
nasm -f bin "$BOOTDIR/stage1.asm" -o /tmp/stage1.bin
nasm -f bin "$BOOTDIR/stage2.asm" -o /tmp/stage2.bin

# Write stage1 to MBR (sector 0)
dd if=/tmp/stage1.bin of="$OUT" bs=512 count=1 conv=notrunc 2>/dev/null

# Write stage2 to sector 1
dd if=/tmp/stage2.bin of="$OUT" bs=512 seek=1 conv=notrunc 2>/dev/null

# Slot guard: kernel must fit primary slot (287 sectors, backup at 351)
KSZ=$(stat -c %s $TOPDIR/build/kernel.hbo)
if [ $KSZ -gt 146944 ]; then echo $"FATAL: kernel.hbo $KSZ bytes exceeds slot"; exit 1; fi

# Write kernel at LBA 64 (loaded by stage2)
dd if="$TOPDIR/build/kernel.hbo" of="$OUT" bs=512 seek=64 conv=notrunc 2>/dev/null

# Create FAT32 partition image at PART_LBA
PART_SIZE_BYTES=$((PART_SECTORS * 512))
PART_SIZE_KB=$((PART_SIZE_BYTES / 1024))

rm -f /tmp/fatpart.img
mkfs.vfat -F 32 -n "HILALOS" -C /tmp/fatpart.img $PART_SIZE_KB

# Copy files to FAT32 root
mcopy -i /tmp/fatpart.img "$TOPDIR/build/kernel.hbo" ::/hilalos.sys 2>/dev/null || true
mcopy -i /tmp/fatpart.img "$TOPDIR/sdk/test/hello.elf" ::/hello.elf 2>/dev/null || true

# Write FAT32 partition to the image at PART_LBA
dd if=/tmp/fatpart.img of="$OUT" bs=512 seek=$PART_LBA conv=notrunc 2>/dev/null

# Fix MBR partition table: overwrite stage1's hardcoded partition entry
# with correct values matching our layout
python3 -c "
import struct
with open('$OUT', 'r+b') as f:
    data = bytearray(f.read(512))
    # Partition entry 1 at offset 0x1BE
    data[0x1BE] = 0x80                # boot flag
    data[0x1BF] = 0x01                # CHS start head
    data[0x1C0] = 0x01                # CHS start sector/cylinder
    data[0x1C1] = 0x00
    data[0x1C2] = 0x0C                # FAT32 LBA
    # CHS end: approximate
    csize = $PART_SECTORS
    data[0x1C3] = 0xFF
    data[0x1C4] = 0xFF
    data[0x1C5] = 0xFF
    struct.pack_into('<I', data, 0x1C6, $PART_LBA)
    struct.pack_into('<I', data, 0x1CA, $PART_SECTORS)
    # Clear other partition entries (entries 2-4 at 0x1CE, 0x1DE, 0x1EE)
    for e in range(1, 4):
        off = 0x1BE + e * 16
        for j in range(16):
            if off + j < 512:
                data[off + j] = 0
    struct.pack_into('<H', data, 0x1FE, 0xAA55)
    f.seek(0)
    f.write(data)
"

rm -f /tmp/stage1.bin /tmp/stage2.bin /tmp/fatpart.img
echo "BIOS image created: $OUT (${SIZE_MB}MB, FAT32 partition at LBA $PART_LBA)"
