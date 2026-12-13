#!/bin/bash
cd /home/nsd/hilal_os || exit 1
echo "=== SRC grep ==="
grep -rn "Auto-boot" kernel/ 2>/dev/null | head -8
BM=$(grep -rln "HILAL BOOT MANAGER" kernel/ 2>/dev/null | head -1)
echo "BM_FILE=$BM"
grep -n "Shell\|hilalos.sys\|TFTP\|Diagnostics\|countdown\|timeout\|ticks\|default" "$BM" 2>/dev/null | head -50
echo "=== QEMU run2 ==="
pkill -f qemu-system-x86_64 2>/dev/null; sleep 1
rm -f /tmp/qz2.log /tmp/qz2a.ppm /tmp/qz2b.ppm /tmp/qz2c.ppm /tmp/qmon2.sock
( timeout 240 qemu-system-x86_64 -drive file=/tmp/diag_autogui.img,format=raw,cache=none -display none -serial file:/tmp/qz2.log -m 512 -monitor unix:/tmp/qmon2.sock,server,nowait >/dev/null 2>&1 & )
sleep 50
python3 -c "
import socket,time
s=socket.socket(socket.AF_UNIX,socket.SOCK_STREAM); s.connect('/tmp/qmon2.sock')
time.sleep(0.5)
s.sendall(b'screendump /tmp/qz2a.ppm\n'); time.sleep(3)
print('A ok (t=50)')
"
sleep 60
python3 -c "
import socket,time
s=socket.socket(socket.AF_UNIX,socket.SOCK_STREAM); s.connect('/tmp/qmon2.sock')
time.sleep(0.5)
s.sendall(b'screendump /tmp/qz2b.ppm\n'); time.sleep(3)
print('B ok (t=110)')
s.sendall(b'sendkey ret\n'); time.sleep(6)
s.sendall(b'screendump /tmp/qz2c.ppm\n'); time.sleep(3)
s.sendall(b'quit\n'); time.sleep(1)
print('C ok (t=116, ret gonderildi)')
"
sleep 3
pkill -f qemu-system-x86_64 2>/dev/null
echo "=== serial tail ==="
tail -c 700 /tmp/qz2.log 2>/dev/null | tr '\r' '\n' | tail -15
echo "=== png conv ==="
python3 -c "
import zlib,struct
def conv(src,dst):
    d=open(src,'rb').read(); p=d.split(b'\n',3); w,h=map(int,p[1].split()); raw=p[3]
    rows=b''.join(b'\x00'+raw[y*w*3:(y+1)*w*3] for y in range(h))
    def ch(t,data): return struct.pack('>I',len(data))+t+data+struct.pack('>I',zlib.crc32(t+data)&0xffffffff)
    png=b'\x89PNG\r\n\x1a\n'+ch(b'IHDR',struct.pack('>IIBBBBB',w,h,8,2,0,0,0))+ch(b'IDAT',zlib.compress(rows,6))+ch(b'IEND',b'')
    open(dst,'wb').write(png); print('OK',dst)
for a,b in [('/tmp/qz2a.ppm','/tmp/qz2a.png'),('/tmp/qz2b.ppm','/tmp/qz2b.png'),('/tmp/qz2c.ppm','/tmp/qz2c.png')]:
    try: conv(a,b)
    except Exception as e: print('ERR',a,e)
"
echo DO2_DONE
