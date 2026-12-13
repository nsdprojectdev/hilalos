#!/bin/bash
set -u
SRC=/home/nsd/hilal_backups/hilalos_p53kbd.img
IMG=/tmp/qv/p53.img
mkdir -p /tmp/qv/srv
cp -f /tmp/tftp/boot.hbo /tmp/qv/srv/boot.hbo
cp -f "$SRC" "$IMG"
pkill -f "^qemu-system-x86_64" 2>/dev/null
sleep 0.5
rm -f /tmp/qv/p53mon.sock /tmp/qv/p53.sock /tmp/qv/qemu.pid /tmp/qv/e*.ppm /tmp/qv/e*.png

qemu-system-x86_64 \
  -drive file="$IMG",format=raw,cache=none \
  -display none -m 512 \
  -serial unix:/tmp/qv/p53.sock,server,nowait \
  -monitor unix:/tmp/qv/p53mon.sock,server,nowait \
  -netdev user,id=n0,tftp=/tmp/qv/srv -device e1000,netdev=n0 \
  -pidfile /tmp/qv/qemu.pid -daemonize >/tmp/qv/qemu.err 2>&1
echo "QEMU_LAUNCH_RC=$?"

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

def sendkey(k):
    mon.sendall(("sendkey %s\n" % k).encode())
    print("SENDKEY %s at t=%.1f" % (k, time.time()-t0))
    sys.stdout.flush()

def shot(i):
    mon.sendall(("screendump /tmp/qv/e%02d.ppm\n" % i).encode())
    time.sleep(0.7)
    mdrain()

# t=1.5: BIOS-level key to satisfy stage1 USB:[10] key-wait
while time.time() - t0 < 1.5:
    sdrain(); time.sleep(0.1)
sendkey("spc")
while time.time() - t0 < 3.5:
    sdrain(); time.sleep(0.1)
sendkey("spc")

seen_menu = False
for i, tmark in enumerate([6, 12, 18, 24, 30, 36, 42, 50, 58, 66, 74, 82]):
    while time.time() - t0 < tmark:
        sdrain(); time.sleep(0.2)
    sdrain()
    if not seen_menu and b"HILAL BOOT MANAGER" in sbuf:
        seen_menu = True
        print("MENU_DETECTED_ON_SERIAL t=%.1f" % (time.time()-t0))
    shot(i + 1)
    print("SHOT e%02d t=%.0f sersize=%d" % (i + 1, time.time()-t0, len(sbuf)))
    sys.stdout.flush()

sdrain()
print("FINAL sersize=%d" % len(sbuf))
ser.close()
try: mon.sendall(b"quit\n")
except Exception: pass
mon.close()
PY

[ -f /tmp/qv/qemu.pid ] && kill "$(cat /tmp/qv/qemu.pid)" 2>/dev/null
pkill -f "^qemu-system-x86_64" 2>/dev/null
for f in /tmp/qv/e*.ppm; do
  [ -f "$f" ] && convert "$f" "${f%.ppm}.png" 2>/dev/null
done
echo SCRIPT_DONE
