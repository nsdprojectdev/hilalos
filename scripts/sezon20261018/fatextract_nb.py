import struct, hashlib
OFF = 327680

def extract(img, name):
    f = open(img, 'rb')
    f.seek(OFF); bs = f.read(512)
    bps = struct.unpack('<H', bs[11:13])[0]
    spc = bs[13]
    rsvd = struct.unpack('<H', bs[14:16])[0]
    nf = bs[16]
    fatsz = struct.unpack('<I', bs[36:40])[0]
    rootc = struct.unpack('<I', bs[44:48])[0]
    heap = (rsvd + nf * fatsz) * bps
    def clus_off(cl):
        return OFF + heap + (cl - 2) * spc * bps
    f.seek(clus_off(rootc)); buf = f.read(spc * bps)
    files = []
    for i in range(0, len(buf), 32):
        e = buf[i:i+32]
        if e[0] == 0: break
        if e[0] == 0xE5: continue
        if e[11] & 0x0F == 0x0F: continue
        n = (e[0:8].decode('ascii', 'replace').rstrip() + "." + e[8:11].decode('ascii', 'replace').rstrip()).strip('.')
        cl = (struct.unpack('<H', e[20:22])[0] << 16) | struct.unpack('<H', e[26:28])[0]
        sz = struct.unpack('<I', e[28:32])[0]
        files.append((n, cl, sz))
        if n.upper() == name.upper():
            f.seek(clus_off(cl)); d = f.read(sz)
            return d, sz, cl, files
    return None, 0, 0, files

for img in ['/home/nsd/hilal_os/boot/autogui.img', '/tmp/diag_autogui.img']:
    d, sz, cl, files = extract(img, 'hilalos.sys')
    print("IMG:", img)
    for x in files: print("   file:", x)
    if d is None:
        print("   hilalos.sys NOT FOUND")
    else:
        print("   hilalos.sys size", sz, "clus", cl, "md5", hashlib.md5(d).hexdigest())

for img in ['/home/nsd/hilal_os/boot/autogui.img', '/tmp/diag_autogui.img']:
    f = open(img, 'rb'); f.seek(OFF); bs = f.read(96)
    print("FATBS", img, bs[:64].hex())
