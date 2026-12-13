#!/usr/bin/env python3
import sys, hashlib

SRC = "/home/nsd/hilal_os/boot/noreap_usb_v3.img"
DST = "/home/nsd/hilal_os/boot/noreap_usb_v31.img"

img = bytearray(open(SRC, "rb").read())
orig = bytes(img)

def patch(off, old, new, name):
    have = bytes(img[off:off+len(old)])
    if have != old:
        print(f"HATA: {name}: offset 0x{off:X}: beklenen {old.hex(' ')} ama {have.hex(' ')} bulundu!")
        sys.exit(1)
    img[off:off+len(new)] = new
    print(f"OK  {name}: off 0x{off:X}: {len(old)}B -> {len(new)}B")

# ---- MBR: v3 wrapper (44B) -> v3.1 wrapper (52B, her denemede int13/AH=0 disk reset) ----
old_mbr = bytes.fromhex("66A1857D66A3CE7DC606D27D0066A1CE7D66A3857D8A167B7DE815FF730DFE06D27D803ED27D1472E4F9C3C3")
w = bytes.fromhex(
    "66A1857D"        # mov eax,[0x7d85]  ; spt+heads kaydet
    "66A3CE7D"        # mov [0x7dce],eax
    "C606D27D00"      # mov byte [0x7dd2],0
    "66A1CE7D"        # loop: mov eax,[0x7dce] ; geometri geri yukle
    "66A3857D"        # mov [0x7d85],eax
    "8A167B7D"        # mov dl,[0x7d7b]
    "31C0"            # xor ax,ax
    "CD13"            # int 0x13          ; DISK RESET
    "8A167B7D"        # mov dl,[0x7d7b]   ; reset DL'yi ezmis olabilir
    "E80DFF"          # call 0xBA
    "730D"            # jnc ok
    "FE06D27D"        # inc byte [0x7dd2]
    "803ED27D14"      # cmp byte [0x7dd2],0x14
    "72DC"            # jb loop
    "F9"              # stc
    "C3"              # ret
    "C3"              # ok: ret
)
assert len(w) == 52, len(w)
assert w[0x21:0x24] == bytes.fromhex("E80DFF")   # call -> 0x7CBA
assert w[0x24:0x26] == bytes.fromhex("730D")     # jnc -> ok (0x33)
assert w[0x2F:0x31] == bytes.fromhex("72DC")     # jb -> loop (0x0D)
patch(0x189, old_mbr, w, "MBR: v3 -> v3.1 (disk reset)")

# ---- Blob: v3 wrapper (41B) -> v3.1 wrapper (49B, her denemede disk reset) ----
B = 0x200
old_s2 = bytes.fromhex("C606200514A11E05A31805C70616051F0166C706120500000400E88DFB7309FE0E200575E0CD1990C3")
w2 = bytes.fromhex(
    "C6062005"  "14"            # mov byte [0x520],0x14
    "A11E05"                    # mov ax,[0x51e]
    "A31805"                    # mov [0x518],ax
    "C7061605"  "1F01"          # mov word [0x516],0x11f
    "66C7061205" "00000400"     # mov dword [0x512],0x40000
    "8A161005"                  # mov dl,[0x510]     ; reset icin drive
    "31C0"                      # xor ax,ax
    "CD13"                      # int 0x13          ; DISK RESET
    "E885FB"                    # call 0x1AA (rutin DL'yi [0x510]'dan kendi okur)
    "7309"                      # jnc ok
    "FE0E2005"                  # dec byte [0x520]
    "75D8"                      # jnz loop
    "CD19"                      # int 0x19
    "90"                        # nop
    "C3"                        # ok: ret
)
assert len(w2) == 49, len(w2)
assert w2[0x22:0x25] == bytes.fromhex("E885FB")  # call -> 0x101AA
assert w2[0x25:0x27] == bytes.fromhex("7309")    # jnc -> ok (0x30)
assert w2[0x2B:0x2D] == bytes.fromhex("75D8")    # jnz -> loop (0x05)
patch(B+0x600, old_s2, w2, "S2: v3 -> v3.1 (disk reset)")

# ---- E01 sonrasi tus bekleme kaldir: otomatik reboot (bozuk klavye icin) ----
patch(0x149, bytes.fromhex("31C0CD16"), bytes.fromhex("90909090"), "MBR: int16 bekleme -> NOP")

# ---- sayac kontrol ----
cnt = img[639*512]
print("sayac (LBA639):", cnt)
if cnt != 0:
    print("UYARI: sayac 0 degil!")

open(DST, "wb").write(bytes(img))
print("yazildi:", DST)
print("v3  md5:", hashlib.md5(orig).hexdigest())
print("v31 md5:", hashlib.md5(bytes(img)).hexdigest())
