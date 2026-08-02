#!/bin/bash
# HilalOS USB-ready disk image creator
# GPT + FAT32 ESP for UEFI

OUT="${1:-hilalos.img}"
SIZE="${2:-64}"

BOOTDIR="$(dirname "$0")"
TOPDIR="$(dirname "$BOOTDIR")"

echo "Creating $OUT (${SIZE}M)..."

# Create raw image
dd if=/dev/zero of="$OUT" bs=1M count="$SIZE" status=none || exit 1

# Single GPT partition: ESP from 1MiB to end
parted -s "$OUT" mklabel gpt || exit 1
parted -s "$OUT" mkpart ESP fat32 1MiB 100% || exit 1
parted -s "$OUT" set 1 boot on || exit 1

# Partition size
SIZE_KB=$(( (SIZE-1) * 1024 * 1024 / 1024 ))

# Create FAT32 filesystem
rm -f /tmp/esp.img
mkfs.vfat -F 32 -n "HILALOS" -C /tmp/esp.img $SIZE_KB || exit 1

# Inject boot files
mmd -i /tmp/esp.img ::/EFI 2>/dev/null
mmd -i /tmp/esp.img ::/EFI/BOOT 2>/dev/null
mcopy -i /tmp/esp.img "$BOOTDIR/BOOTX64.EFI" ::/EFI/BOOT/BOOTX64.EFI || exit 1
mcopy -i /tmp/esp.img "$TOPDIR/kernel/kernel.hbo" ::/hilalos.sys || exit 1
echo "\\\\EFI\\\\BOOT\\\\BOOTX64.EFI" | mcopy -i /tmp/esp.img - ::/startup.nsh || exit 1

# Write ESP partition to disk
dd if=/tmp/esp.img of="$OUT" bs=1M seek=1 count=$((SIZE-1)) conv=notrunc || exit 1

rm -f /tmp/esp.img
echo "Image created: $OUT"
echo "Ready: dd if=$OUT of=/dev/sdX bs=1M status=progress"
