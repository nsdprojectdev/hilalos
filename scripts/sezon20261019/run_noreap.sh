#!/bin/bash
set -u
SRC=/home/nsd/hilal_os/boot/noreap_usb.img
IMG=/tmp/qv/noreap_t.img
cp -f "$SRC" "$IMG"
pkill -f "^qemu-system-x86_64" 2>/dev/null
sleep 0.5
rm -f /tmp/qv/p53mon.sock /tmp/qv/p53.sock /tmp/qv/qemu.pid /tmp/qv/n*.ppm /tmp/qv/n*.png

qemu-system-x86_64 \
  -drive file="$IMG",format=raw,cache=none \
  -display none -m 512 \
  -serial unix:/tmp/qv/p53.sock,server,nowait \
  -monitor unix:/tmp/qv/p53mon.sock,server,nowait \
  -netdev user,id=n0 -device e1000,netdev=n0 \
  -pidfile /tmp/qv/qemu.pid -daemonize >/tmp/qv/qemu.err 2>&1
echo "QEMU_LAUNCH_RC=$?"
echo "NOT: hic sendkey YOK - tus basilmadan boot test ediliyor"

python3 - <<'PY'
import socket, time, sys
t0 = time.time()
ser = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
ser.settimeout(5)
ser.connect('/tmp/qv/p53.sock')
ser.setblocking(False)
sbuf = bytearray()
printed = 0
def sdrain():
    global printed
    try:
        while True:
            d = ser.recv(65536)
            if not d: break
            sbuf.extend(d)
    except BlockingIOError: pass
    except Exception: pass
    if len(sbuf) > printed:
        chunk = bytes(sbuf[printed:printed+3000]).decode('utf-8', 'replace')
        print("SERIAL[t=%.1f]: %s" % (time.time()-t0, chunk.replace('\r', '')))
        sys.stdout.flush()
        printed = len(sbuf)

mon = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
mon.settimeout(10)
mon.connect('/tmp/qv/p53mon.sock')
mon.setblocking(False)
def mdrain():
    try:
        while True:
            d = mon.recv(65536)
            if not d: break
    except BlockingIOError: pass
    except Exception: pass
def shot(i):
    mon.sendall(("screendump /tmp/qv/n%02d.ppm\n" % i).encode())
    time.sleep(0.7); mdrain()

for i, m in enumerate([12, 25, 40, 55, 70]):
    while time.time() - t0 < m:
        sdrain(); mdrain(); time.sleep(0.2)
    shot(i + 1)
    print("SHOT n%02d t=%.0f sersize=%d" % (i + 1, time.time()-t0, len(sbuf)))
sdrain()
print("FINAL sersize=%d" % len(sbuf))
ser.close()
try: mon.sendall(b"quit\n")
except Exception: pass
mon.close()
PY
[ -f /tmp/qv/qemu.pid ] && kill "$(cat /tmp/qv/qemu.pid)" 2>/dev/null
pkill -f "^qemu-system-x86_64" 2>/dev/null
for f in /tmp/qv/n*.ppm; do
  [ -f "$f" ] && convert "$f" "${f%.ppm}.png" 2>/dev/null
done
echo SCRIPT_DONE
