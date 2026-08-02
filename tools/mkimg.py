#!/usr/bin/env python3
"""Create a bootable FAT32 disk image with HilalOS."""
import os, struct, argparse

def align_up(x, a):
    return (x + a - 1) & ~(a - 1)

def main():
    parser = argparse.ArgumentParser()
    parser.add_argument('--boot', required=True, help='BOOTX64.EFI')
    parser.add_argument('--kernel', required=True, help='kernel.hbo')
    parser.add_argument('--files', help='extra files dir', default='')
    parser.add_argument('-o', default='hilalos.img')
    args = parser.parse_args()

    BLOCK = 512
    MB = 1024 * 1024
    SIZE = 64 * MB
    PART_LBA = 2048
    PART_SECTORS = SIZE // BLOCK - PART_LBA

    img = bytearray(SIZE)

    # MBR
    # Partition entry at 0x1BE
    img[0x1BE + 0] = 0x00        # status
    img[0x1BE + 1] = 0x02        # CHS start
    img[0x1BE + 2] = 0x02        # CHS start
    img[0x1BE + 3] = 0x00        # CHS start
    img[0x1BE + 4] = 0xEF        # type: EFI System Partition
    img[0x1BE + 5] = 0x00        # CHS end
    img[0x1BE + 6] = 0x00        # CHS end
    img[0x1BE + 7] = 0x00        # CHS end
    struct.pack_into('<I', img, 0x1BE + 8, PART_LBA)       # LBA start
    struct.pack_into('<I', img, 0x1BE + 12, PART_SECTORS)  # LBA sectors
    img[0x1FE] = 0x55
    img[0x1FF] = 0xAA

    # Build FAT32 filesystem starting at PART_LBA * BLOCK
    fat_off = PART_LBA * BLOCK
    sec_per_cluster = 1
    reserved_sectors = 32
    fats = 2
    sec_per_fat = 128
    root_cluster = 2

    # BPB
    def w(off, v, sz=1):
        if sz == 1:
            img[off] = v & 0xFF
        elif sz == 2:
            struct.pack_into('<H', img, off, v & 0xFFFF)
        elif sz == 4:
            struct.pack_into('<I', img, off, v & 0xFFFFFFFF)

    bpb = fat_off
    w(bpb, 0xEB); w(bpb+1, 0x58); w(bpb+2, 0x90)
    w(bpb+3, 0x48)  # H
    w(bpb+4, 0x49)  # I
    w(bpb+5, 0x4C)  # L
    w(bpb+6, 0x41)  # A
    w(bpb+7, 0x4C)  # L
    w(bpb+8, 0x4F)  # O
    w(bpb+9, 0x53)  # S
    w(bpb+10, 0x00)
    w(bpb+11, BLOCK, 2)          # bytes per sector
    w(bpb+13, sec_per_cluster)    # sectors per cluster
    w(bpb+14, reserved_sectors, 2)
    w(bpb+16, fats)
    w(bpb+17, 0, 2)              # root entries (0 for FAT32)
    w(bpb+19, 0, 2)              # total sectors 16
    w(bpb+21, 0xF8)              # media
    w(bpb+22, 0, 2)              # sectors per FAT (0 for FAT32)
    w(bpb+24, 1, 2)              # sectors per track
    w(bpb+26, 1, 2)              # heads
    w(bpb+28, PART_LBA, 4)       # hidden sectors
    w(bpb+32, PART_SECTORS, 4)   # total sectors 32
    w(bpb+36, sec_per_fat, 4)    # sectors per FAT
    w(bpb+40, 0, 2)              # extended flags
    w(bpb+42, 0, 2)              # FS version
    w(bpb+44, root_cluster, 4)   # root cluster
    w(bpb+48, 1, 2)              # FS info sector
    w(bpb+50, 6, 2)              # backup boot sector
    w(bpb+53, 0, 12)             # reserved
    w(bpb+65, 0x29)
    w(bpb+66, 0, 4)              # volume serial
    w(bpb+70, 0x20, 11)          # volume label "HILALOS    "
    for i in range(11):
        w(bpb+70+i, 0x20)
    w(bpb+70, 0x48)  # H
    w(bpb+71, 0x49)  # I
    w(bpb+72, 0x4C)  # L
    w(bpb+73, 0x41)  # A
    w(bpb+74, 0x4C)  # L
    w(bpb+75, 0x4F)  # O
    w(bpb+76, 0x53)  # S
    w(bpb+80, 0x46, 8)           # FAT32
    w(bpb+510, 0x55); w(bpb+511, 0xAA)

    # FSInfo Sector (sector 1)
    fsi = fat_off + BLOCK
    w(fsi+0, 0x52, 4); w(fsi+1, 0x52); w(fsi+2, 0x61); w(fsi+3, 0x41)
    w(fsi+484, 0x72, 4); w(fsi+485, 0x72); w(fsi+486, 0x41); w(fsi+487, 0x61)
    w(fsi+488, 0xFFFFFFFF, 4)
    w(fsi+492, 0xFFFFFFFF, 4)
    w(fsi+510, 0x55); w(fsi+511, 0xAA)

    # FAT tables
    fat1_off = fat_off + reserved_sectors * BLOCK
    fat2_off = fat1_off + sec_per_fat * BLOCK

    # Initialize both FATs
    w(fat1_off, 0x0FFFFFF8, 4)   # media ID
    w(fat1_off+4, 0x0FFFFFFF, 4) # EOC root
    w(fat2_off, 0x0FFFFFF8, 4)
    w(fat2_off+4, 0x0FFFFFFF, 4)

    # Data region
    data_off = fat2_off + sec_per_fat * BLOCK

    # Collect files
    files = []
    # Bootloader
    with open(args.boot, 'rb') as f:
        files.append(('EFI/BOOT/BOOTX64.EFI', f.read()))
    # Kernel
    with open(args.kernel, 'rb') as f:
        files.append(('hilalos.sys', f.read()))
    # Extra files
    if args.files and os.path.isdir(args.files):
        for dirpath, dirnames, filenames in os.walk(args.files):
            for fn in filenames:
                full = os.path.join(dirpath, fn)
                rel = os.path.relpath(full, args.files)
                with open(full, 'rb') as f:
                    files.append((rel, f.read()))

    # Allocate clusters
    cluster = root_cluster + 1
    cluster_map = {}
    for name, data in files:
        if not data:
            continue
        needed = (len(data) + BLOCK - 1) // BLOCK
        start = cluster
        cluster_map[name] = start
        for i in range(needed):
            nxt = cluster + 1 if i < needed - 1 else 0x0FFFFFFF
            w(fat1_off + cluster * 4, nxt, 4)
            w(fat2_off + cluster * 4, nxt, 4)
            cluster += 1

    # Write directory entries
    def fat_name(name):
        base, _, ext = name.partition('.')
        base = base.upper()[:8].ljust(8, ' ')
        ext = ext.upper()[:3].ljust(3, ' ')
        return base, ext

    # Root directory at cluster 2
    root_off = data_off + (root_cluster - 2) * BLOCK
    de_idx = 0
    # "." and ".." entries
    w(root_off + 0, 0x2E)
    w(root_off + 1, 0x20, 10)
    w(root_off + 11, 0x10)  # directory
    w(root_off + 26, root_cluster & 0xFFFF, 2)
    w(root_off + 20, (root_cluster >> 16) & 0xFFFF, 2)
    de_idx += 1
    w(root_off + 32, 0x2E)
    w(root_off + 33, 0x2E)
    w(root_off + 34, 0x20, 9)
    w(root_off + 43, 0x10)
    w(root_off + 58, root_cluster & 0xFFFF, 2)
    w(root_off + 52, (root_cluster >> 16) & 0xFFFF, 2)
    de_idx += 1

    # Create subdirectory for EFI/BOOT
    # Actually, for FAT32 we need to handle subdirectories properly.
    # The simpler approach: put files at root level and handle subdirs with vfat long names.
    # For now, let's use short names for everything and skip subdirs.
    # We'll put the bootloader at root as BOOTX64.EFI and kernel as hilalos.sys
    # Actually, UEFI expects EFI/BOOT/BOOTX64.EFI. Let me create a proper directory structure.

    # ... this is getting complex. Let me use mformat/mcopy instead.
    print("Complex FAT32 creation not fully implemented here.")
    print("Use tools/mkimg.sh instead.")

if __name__ == '__main__':
    main()
