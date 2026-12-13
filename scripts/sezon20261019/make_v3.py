#!/usr/bin/env python3
import sys, hashlib

SRC = "/home/nsd/hilal_os/boot/noreap_usb_v2.img"
DST = "/home/nsd/hilal_os/boot/noreap_usb_v3.img"

img = bytearray(open(SRC, "rb").read())
orig = bytes(img)

def patch(off, old, new, name):
    have = bytes(img[off:off+len(old)])
    if have != old:
        print(f"HATA: {name}: offset 0x{off:X}: beklenen {old.hex(' ')} ama {have.hex(' ')} bulundu!")
        sys.exit(1)
    img[off:off+len(new)] = new
    print(f"OK  {name}: off 0x{off:X}: {old.hex(' ')} -> {new.hex(' ')}")

# ---- MBR patch ----
# call 0xBA -> call wrapper@0x189
patch(0x67, bytes.fromhex("E85000"), bytes.fromhex("E81F01"), "MBR: call->retry")

# wrapper @ file 0x189 (mem 0x7D89), 44 bayt, RESUME mantigi:
#   rutin hata yolunda [0x7d83]=basarisiz LBA (resume), [0x7d7d]=dest (her basarida ilerler)
#   [0x7d85]/[0x7d87] geometri EZILIR -> her denemede geri yukle
# gecici degiskenler: 0x7DCE (geometri dword), 0x7DD2 (sayac) - bos partition girisleri, RAM'de zararsiz
w = bytes.fromhex(
    "66A1857D"        # mov eax,[0x7d85]  ; spt+heads kaydet
    "66A3CE7D"        # mov [0x7dce],eax
    "C606D27D00"      # mov byte [0x7dd2],0
    "66A1CE7D"        # loop: mov eax,[0x7dce] ; geometri geri yukle
    "66A3857D"        # mov [0x7d85],eax
    "8A167B7D"        # mov dl,[0x7d7b]
    "E815FF"          # call 0xBA
    "730D"            # jnc ok
    "FE06D27D"        # inc byte [0x7dd2]
    "803ED27D14"      # cmp byte [0x7dd2],0x14
    "72E4"            # jb loop
    "F9"              # stc
    "C3"              # ret
    "C3"              # ok: ret
)
assert len(w) == 44, len(w)
# rel dogrulama
assert w[0x19:0x1C] == bytes.fromhex("E815FF")
assert w[0x1C:0x1E] == bytes.fromhex("730D")
assert w[0x27:0x29] == bytes.fromhex("72E4")
patch(0x189, bytes(44), w, "MBR: retry wrapper")

# ---- Stage2 blob patch (blob = image offset 0x200'den) ----
B = 0x200
# call 0x1AA -> call wrapper@0x10600 (blob off 0x600)
patch(B+0xE8, bytes.fromhex("E8BF00"), bytes.fromhex("E81505"), "S2: call->retry")

w2 = bytes.fromhex(
    "C6062005"  "14"            # mov byte [0x520],0x14      (5)
    "A11E05"                    # mov ax,[0x51e]             (3)
    "A31805"                    # mov [0x518],ax             (3)
    "C7061605"  "1F01"          # mov word [0x516],0x11f     (6)
    "66C7061205" "00000400"     # mov dword [0x512],0x40000  (10)
    "E88DFB"                    # call 0x1AA                 (3)
    "7309"                      # jnc ok                     (2)
    "FE0E2005"                  # dec byte [0x520]           (4)
    "75E0"                      # jnz loop                   (2)
    "CD19"                      # int 0x19                   (2)
    "90"                        # nop                        (1)
    "C3"                        # ok: ret                    (1)
)
assert len(w2) == 41, len(w2)
# rel dogrulama
assert w2[0x1A:0x1D] == bytes.fromhex("E88DFB")
assert w2[0x1D:0x1F] == bytes.fromhex("7309")
assert w2[0x23:0x25] == bytes.fromhex("75E0")
patch(B+0x600, bytes(41), w2, "S2: retry wrapper")

# ---- sayac sifirla ----
patch(639*512, b"\x00", b"\x00", "sayac=0 (zaten 0)")

open(DST, "wb").write(bytes(img))
print("yazildi:", DST)
print("v2 md5:", hashlib.md5(orig).hexdigest())
print("v3 md5:", hashlib.md5(bytes(img)).hexdigest())
