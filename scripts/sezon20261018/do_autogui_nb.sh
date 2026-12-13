#!/bin/bash
cd /home/nsd/hilal_os || exit 1
echo "=== STEP1 build image ==="
cp build/kernel.hbo /tmp/kernel_v9.bak
cp build/autogui_kernel.hbo build/kernel.hbo
bash boot/mkimg_bios.sh /tmp/diag_autogui.img
RC=$?
cp /tmp/kernel_v9.bak build/kernel.hbo
echo "MKIMG_RC=$RC"
ls -la /tmp/diag_autogui.img
cp /tmp/diag_autogui.img boot/autogui_fresh.img
echo "=== STEP2 verify image ==="
python3 -c "
img=open('/tmp/diag_autogui.img','rb').read()
k=open('/home/nsd/hilal_os/build/autogui_kernel.hbo','rb').read()
print('IMG_SIZE',len(img))
print('MBR',img[510:512].hex())
print('KERNEL_MATCH',img[32768:32768+len(k)]==k)
"
echo "=== STEP2b tftp payload guard ==="
md5sum /tmp/tftp/boot.hbo build/kernel.hbo 2>/dev/null
sudo -n cp build/kernel.hbo /tmp/tftp/boot.hbo 2>/dev/null
md5sum /tmp/tftp/boot.hbo 2>/dev/null
echo "=== STEP3 qemu boot ==="
pkill -f qemu-system-x86_64 2>/dev/null; sleep 1
rm -f /tmp/qz_autogui.log /tmp/qz_autogui.ppm /tmp/qmon_autogui.sock /tmp/qz_autogui.png
( timeout 100 qemu-system-x86_64 -drive file=/tmp/diag_autogui.img,format=raw,cache=none -display none -serial file:/tmp/qz_autogui.log -m 512 -monitor unix:/tmp/qmon_autogui.sock,server,nowait >/dev/null 2>&1 & )
sleep 50
python3 -c "
import socket,time
try:
    s=socket.socket(socket.AF_UNIX,socket.SOCK_STREAM); s.connect('/tmp/qmon_autogui.sock')
    time.sleep(0.5)
    s.sendall(b'screendump /tmp/qz_autogui.ppm\n'); time.sleep(3)
    s.sendall(b'quit\n'); time.sleep(1)
    print('SCREENDUMP_OK')
except Exception as e:
    print('SCREENDUMP_ERR',e)
"
sleep 2
pkill -f qemu-system-x86_64 2>/dev/null
echo "=== STEP4 serial ==="
wc -c /tmp/qz_autogui.log 2>/dev/null
tail -c 1200 /tmp/qz_autogui.log 2>/dev/null | tr '\r' '\n' | tail -30
echo "=== STEP5 markers ==="
tr '\r' '\n' < /tmp/qz_autogui.log 2>/dev/null | grep -ao "HilalOS\|hilal>\|GUI\|gui\|TCok\|AUTOPING\|HEAL\|FAULT\|EXC\|panic\|triple\|K[0-9]" | sort | uniq -c | head -20
echo "=== STEP6 ppm2png ==="
python3 -c "
import zlib,struct
try:
    d=open('/tmp/qz_autogui.ppm','rb').read()
    p=d.split(b'\n',3)
    w,h=map(int,p[1].split()); raw=p[3]
    rows=b''.join(b'\x00'+raw[y*w*3:(y+1)*w*3] for y in range(h))
    def ch(t,data):
        return struct.pack('>I',len(data))+t+data+struct.pack('>I',zlib.crc32(t+data)&0xffffffff)
    png=b'\x89PNG\r\n\x1a\n'+ch(b'IHDR',struct.pack('>IIBBBBB',w,h,8,2,0,0,0))+ch(b'IDAT',zlib.compress(rows,6))+ch(b'IEND',b'')
    open('/tmp/qz_autogui.png','wb').write(png)
    print('PNG_OK',w,h)
    nb=0; tot=0
    for i in range(0,len(raw)-3,3*97):
        r,g,b=raw[i],raw[i+1],raw[i+2]; tot+=1
        if r+g+b>30: nb+=1
    print('nonblack_ratio',round(nb/max(tot,1),3))
except Exception as e:
    print('PNG_ERR',e)
"
echo DO_AUTOGUI_DONE
