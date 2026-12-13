#!/bin/bash
set -u
cd /home/nsd/hilal_os || exit 1
echo "=== STEP0 backup ==="
if grep -q "auto-netboot" kernel/bootmenu.c; then
  echo "SRC_ALREADY_PATCHED restoring"
  cp /tmp/bootmenu.c.bak_pre_usbauto kernel/bootmenu.c || exit 1
fi
cp kernel/bootmenu.c /tmp/bootmenu.c.bak_pre_usbauto && echo BK_OK
python3 - <<'PYEOF' || { echo PATCH_FAIL; exit 1; }
p='/home/nsd/hilal_os/kernel/bootmenu.c'
s=open(p).read()
assert 'bm_net_screen' not in s, "already patched"
anchor1='    bm_build_list();\n\n    int timer_on = 1;'
block='''    bm_build_list();

    /* USB/disk fresh boot: auto-netboot (retry x3, then menu fallback). */
    {
        extern u32 g_chain_booted;
        extern int bootmenu_netboot(void);
        if (!g_chain_booted) {
            for (int nb_try = 1; nb_try <= 3; nb_try++) {
                bm_net_screen(nb_try);
                ser_puts("[auto-netboot] attempt\\n");
                if (bootmenu_netboot() == 0) return 0;
                for (volatile u32 _d = 0; _d < 50000000u; _d++) __asm__ volatile("pause");
            }
            ser_puts("[auto-netboot] no server, menu fallback\\n");
        }
    }

    int timer_on = 1;'''
helper='''static void bm_net_screen(int attempt) {
    if (!bm_has_fb) return;
    bm_fill(0, 0, bm_fb_w, bm_fb_h, BM_BG);
    bm_str_center(160, "HILAL AUTO-NETBOOT", BM_WHITE, BM_BG);
    bm_str_center(200, "TFTP 10.0.2.1:boot.hbo", BM_FG, BM_BG);
    {
        char t[24]; int k = 0; const char *pre = "attempt ";
        int j = 0; while (pre[j]) t[k++] = pre[j++];
        t[k++] = '0' + attempt; t[k++] = '/'; t[k++] = '3'; t[k++] = 0;
        bm_str_center(240, t, BM_FG, BM_BG);
    }
    bm_str_center(bm_fb_h - 80, "fetching kernel from netboot server...", BM_FG, BM_BG);
}

int bootmenu_run(void) {'''
anchor2='int bootmenu_run(void) {'
i1=s.find(anchor1); i2=s.find(anchor2)
assert i1>=0, "anchor1 not found"
assert i2>=0, "anchor2 not found"
assert s.count(anchor1)==1, "anchor1 not unique"
assert i1>i2, "anchor order unexpected"
s=s[:i2]+helper+s[i2+len(anchor2):]
s=s.replace(anchor1, block)
open(p,'w').write(s)
print('PATCH_OK')
PYEOF
echo "=== STEP1 build ==="
grep -n "auto-netboot" kernel/bootmenu.c | head -3
make -C kernel > /tmp/mkL.log 2>&1
RC=$?
tail -5 /tmp/mkL.log
[ "$RC" -eq 0 ] || { echo MAKE_FAIL; cp /tmp/bootmenu.c.bak_pre_usbauto kernel/bootmenu.c; exit 1; }
grep -a -c "AUTO-NETBOOT" build/kernel.hbo || true
SZ=$(stat -c %s build/kernel.hbo)
echo "KSZ=$SZ"
[ "$SZ" -le 146944 ] || { echo TOO_BIG; cp /tmp/bootmenu.c.bak_pre_usbauto kernel/bootmenu.c; exit 1; }
[ "$SZ" -gt 126000 ] || { echo SUSPICIOUS_SIZE; cp /tmp/bootmenu.c.bak_pre_usbauto kernel/bootmenu.c; exit 1; }
md5sum build/kernel.hbo
echo "=== STEP2 mkimg ==="
bash boot/mkimg_bios.sh /tmp/launcher_usb.img
RC=$?
cp build/autogui_kernel.hbo build/kernel.hbo
[ "$RC" -eq 0 ] || { echo MKIMG_FAIL; exit 1; }
ls -la /tmp/launcher_usb.img
python3 -c "
img=open('/tmp/launcher_usb.img','rb').read()
k=open('/tmp/launcher_target.hbo','rb').read() if False else None
print('MBR',img[510:512].hex())
print('SIZE',len(img))
"
cp /tmp/launcher_usb.img boot/launcher_usb.img
cp /tmp/bootmenu.c.bak_pre_usbauto kernel/bootmenu.c && echo SRC_RESTORED
echo "=== STEP3 payload guard ==="
md5sum build/kernel.hbo /tmp/tftp/boot.hbo
dd if=/tmp/launcher_usb.img bs=512 skip=64 count=300 2>/dev/null | grep -a -c "AUTO-NETBOOT" || true
echo LCHK
echo "=== STEP4 qemu ==="
pkill -f qemu-system-x86_64 2>/dev/null || true
sleep 1
rm -f /tmp/qzL.log /tmp/qzL1.ppm /tmp/qzL2.ppm /tmp/qmonL.sock
( timeout 400 qemu-system-x86_64 -drive file=/tmp/launcher_usb.img,format=raw,cache=none -display none -serial file:/tmp/qzL.log -m 512 -monitor unix:/tmp/qmonL.sock,server,nowait >/dev/null 2>&1 & )
sleep 50
python3 -c "
import socket,time
s=socket.socket(socket.AF_UNIX,socket.SOCK_STREAM); s.connect('/tmp/qmonL.sock')
time.sleep(0.5)
s.sendall(b'screendump /tmp/qzL1.ppm\n'); time.sleep(3)
print('SC1_OK')
"
sleep 210
python3 -c "
import socket,time
s=socket.socket(socket.AF_UNIX,socket.SOCK_STREAM); s.connect('/tmp/qmonL.sock')
time.sleep(0.5)
s.sendall(b'screendump /tmp/qzL2.ppm\n'); time.sleep(3)
s.sendall(b'quit\n'); time.sleep(1)
print('SC2_OK')
"
sleep 2
pkill -f qemu-system-x86_64 2>/dev/null || true
echo "=== STEP5 serial markers ==="
tr '\r' '\n' < /tmp/qzL.log 2>/dev/null | grep -a 'auto-netboot\|TFTP\|HBO\|jumping\|HilalOS\|menu fallback\|Shell\|AUTOPING\|startaddr\|keyboard' | head -30
echo "=== STEP6 png ==="
python3 - <<'PYEOF'
import zlib,struct
def conv(src,dst):
    try:
        d=open(src,'rb').read(); p=d.split(b'\n',3); w,h=map(int,p[1].split()); raw=p[3]
        rows=b''.join(b'\x00'+raw[y*w*3:(y+1)*w*3] for y in range(h))
        def ch(t,data): return struct.pack('>I',len(data))+t+data+struct.pack('>I',zlib.crc32(t+data)&0xffffffff)
        png=b'\x89PNG\r\n\x1a\n'+ch(b'IHDR',struct.pack('>IIBBBBB',w,h,8,2,0,0,0))+ch(b'IDAT',zlib.compress(rows,6))+ch(b'IEND',b'')
        open(dst,'wb').write(png); print('OK',dst)
    except Exception as e: print('ERR',src,e)
conv('/tmp/qzL1.ppm','/tmp/qzL1.png')
conv('/tmp/qzL2.ppm','/tmp/qzL2.png')
PYEOF
echo NETLAUNCH_DONE
