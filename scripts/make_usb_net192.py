import os, hashlib
os.chdir("/home/nsd/hilal_os")
SRC = "boot/noreap_usb_v31.img"
DST = "boot/hilalos_usb_net192.img"
KER = "build/kernel.hbo"
SLOT = 287 * 512
SLOT_A = 64 * 512
SLOT_B = 351 * 512
CNT = 639 * 512
img = bytearray(open(SRC, "rb").read())
ker = open(KER, "rb").read()
assert ker[:4] == b"HBO\x01", ker[:4]
assert len(ker) <= SLOT, len(ker)
for off, name in ((SLOT_A, "slotA"), (SLOT_B, "slotB")):
    img[off:off+SLOT] = ker + b"\x00" * (SLOT - len(ker))
    print(name, "yazildi", len(ker), "B")
img[CNT] = 0
open(DST, "wb").write(bytes(img))
print("DST:", DST, len(img), "B")
print("md5:", hashlib.md5(bytes(img)).hexdigest())
