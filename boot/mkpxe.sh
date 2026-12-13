#!/bin/bash
set -e
# pxeboot.bin uret: [stub 1024][stage2 PXE_EMBED 32256][kernel HBO]
# Kullanim: mkpxe.sh [kernel.hbo] [cikti.bin]
BOOTDIR="$(dirname "$0")"
KER="${1:-$BOOTDIR/launcher_kernel.hbo}"
OUT="${2:-$BOOTDIR/pxeboot.bin}"

nasm -f bin -DPXE_EMBED "$BOOTDIR/stage2.asm" -o /tmp/stage2_pxe.bin
nasm -f bin "$BOOTDIR/pxestub.asm" -o /tmp/pxestub.bin

[ "$(stat -c%s /tmp/pxestub.bin)" -eq 1024 ]  || { echo "HATA: stub != 1024B"; exit 1; }
[ "$(stat -c%s /tmp/stage2_pxe.bin)" -eq 32256 ] || { echo "HATA: stage2 != 32256B"; exit 1; }
KSZ=$(stat -c%s "$KER")
[ $((KSZ % 2)) -eq 0 ] || { echo "HATA: kernel boyu tek: $KSZ"; exit 1; }

cat /tmp/pxestub.bin /tmp/stage2_pxe.bin "$KER" > "$OUT"
echo "OK pxeboot.bin $(stat -c%s "$OUT") B (stub 1024 + stage2 32256 + kernel $KSZ)"
md5sum "$OUT"
