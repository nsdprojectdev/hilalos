#!/bin/bash
set -e

IMG="${1:-hilalos.img}"
SIZE_MB=64
SECTORS=$((SIZE_MB * 1024 * 1024 / 512))
PART_LBA=2048
PART_SECTORS=$((SECTORS - PART_LBA))

rm -f "$IMG" "${IMG}.part"

# Create partition image
dd if=/dev/zero of="${IMG}.part" bs=512 count=$PART_SECTORS status=none
mkfs.fat -F32 -n "HILALOS" "${IMG}.part" >/dev/null 2>&1

# Copy files
MTOOLS_NO_VFAT=1 SCRIPT_DIR="$(cd "$(dirname "$0")" && pwd)"
PROJECT_DIR="$(cd "$SCRIPT_DIR/.." && pwd)"

mcopy -i "${IMG}.part" "$PROJECT_DIR/boot/BOOTX64.EFI" ::/EFI/BOOT/BOOTX64.EFI 2>/dev/null || {
    # Create directories then copy
    mmd -i "${IMG}.part" ::/EFI 2>/dev/null || true
    mmd -i "${IMG}.part" ::/EFI/BOOT 2>/dev/null || true
    mcopy -i "${IMG}.part" "$PROJECT_DIR/boot/BOOTX64.EFI" ::/EFI/BOOT/BOOTX64.EFI
}
mcopy -i "${IMG}.part" "$PROJECT_DIR/build/kernel.hbo" ::/hilalos.sys
echo "\\\\EFI\\\\BOOT\\\\BOOTX64.EFI" | mcopy -i "${IMG}.part" - ::/startup.nsh

# Create full disk image with MBR
dd if=/dev/zero of="$IMG" bs=512 count=$SECTORS status=none

python3 <<PYEOF
import struct
with open("$IMG", "r+b") as f:
    data = bytearray(f.read())
    # MBR partition entry (type 0xEF, starts LBA $PART_LBA)
    struct.pack_into('<B', data, 0x1BE, 0x00)
    struct.pack_into('<B', data, 0x1BF, 0x02)
    struct.pack_into('<B', data, 0x1C0, 0x02)
    struct.pack_into('<B', data, 0x1C1, 0x00)
    struct.pack_into('<B', data, 0x1C2, 0xEF)
    struct.pack_into('<B', data, 0x1C3, 0x00)
    struct.pack_into('<B', data, 0x1C4, 0x00)
    struct.pack_into('<B', data, 0x1C5, 0x00)
    struct.pack_into('<I', data, 0x1C6, $PART_LBA)
    struct.pack_into('<I', data, 0x1CA, $PART_SECTORS)
    struct.pack_into('<H', data, 0x1FE, 0xAA55)
    f.seek(0)
    f.write(data)

# Inject partition
with open("${IMG}.part", "rb") as src:
    part = src.read()
with open("$IMG", "r+b") as img:
    img.seek($PART_LBA * 512)
    img.write(part)
PYEOF

rm -f "${IMG}.part"
echo "Image created: $IMG ($SIZE_MB MB)"
echo "Ready: dd if=$IMG of=/dev/sdX bs=1M status=progress"
