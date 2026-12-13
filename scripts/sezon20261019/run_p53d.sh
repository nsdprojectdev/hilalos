#!/bin/bash
set -u
SRC=/home/nsd/hilal_backups/hilalos_p53kbd.img
IMG=/tmp/qv/p53.img
mkdir -p /tmp/qv/srv
cp -f /tmp/tftp/boot.hbo /tmp/qv/srv/boot.hbo
cp -f "$SRC" "$IMG"
cp -f "$SRC" /tmp/qv/p53usb.img
pkill -f "^qemu-system-x86_64" 2>/dev/null
sleep 0.5
rm -f /tmp/qv/p53mon.sock /tmp/qv/p53.sock /tmp/qv/qemu.pid /tmp/qv/r*.ppm /tmp/qv/r*.png

qemu-system-x86_64 \
  -drive file="$IMG",format=raw,cache=none \
  -usb -drive id=stick,if=none,file=/tmp/qv/p53usb.img,format=raw -device usb-storage,drive=stick \
  -display none -m 512 \
  -serial unix:/tmp/qv/p53.sock,server,nowait \
  -monitor unix:/tmp/qv/p53mon.sock,server,nowait \
  -netdev user,id=n0,tftp=/tmp/qv/srv -device e1000,netdev=n0 \
  -pidfile /tmp/qv/qemu.pid -daemonize >/tmp/qv/qemu.err 2>&1
echo "QEMU_LAUNCH_RC=$?"

python3 - <<'PY'
import socket, time, sys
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
        t = time.time() - t0
        chunk = bytes(sbuf[printed:printed+4000]).decode('utf-8', 'replace')
        print("SERIAL[t=%.0f]: %s" % (t, chunk.replace('\r', '')))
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
    mon.sendall(("screendump /tmp/qv/r%02d.ppm\n" % i).encode())
    time.sleep(0.8)
    mdrain()

t0 = time.time()
print("T0=0 phase=stage1-usbcountdown")
seen_menu = False
for tick in range(1, 15):
    while time.time() - t0 < tick * 10:
        sdrain(); mdrain(); time.sleep(0.2)
    sdrain()
    if not seen_menu and b"HILAL BOOT MANAGER" in sbuf:
        seen_menu = True
        print("MENU_DETECTED_ON_SERIAL t=%.0f" % (time.time() - t0))
    if tick % 2 == 0:
        shot(tick)
        print("SHOT r%02d t=%.0f sersize=%d" % (tick, time.time() - t0, len(sbuf)))
time.sleep(0.5)
sdrain(); mdrain()
print("FINAL sersize=%d" % len(sbuf))
ser.close()
try: mon.sendall(b"quit\n")
except Exception: pass
mon.close()
PY

[ -f /tmp/qv/qemu.pid ] && kill "$(cat /tmp/qv/qemu.pid)" 2>/dev/null
pkill -f "^qemu-system-x86_64" 2>/dev/null
for f in /tmp/qv/r*.ppm; do
  [ -f "$f" ] && convert "$f" "${f%.ppm}.png" 2>/dev/null
done
ls -la /tmp/qv/r*.png 2>/dev/null | tail -8
echo SCRIPT_DONE
