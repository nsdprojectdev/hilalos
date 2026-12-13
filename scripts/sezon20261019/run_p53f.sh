#!/bin/bash
set -u
SRC=/home/nsd/hilal_backups/hilalos_p53kbd.img
IMG=/tmp/qv/p53.img
mkdir -p /tmp/qv/srv
cp -f /tmp/tftp/boot.hbo /tmp/qv/srv/boot.hbo
cp -f "$SRC" "$IMG"
pkill -f "^qemu-system-x86_64" 2>/dev/null
sleep 0.5
rm -f /tmp/qv/p53mon.sock /tmp/qv/p53.sock /tmp/qv/qemu.pid /tmp/qv/f*.ppm /tmp/qv/f*.png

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
        chunk = bytes(sbuf[printed:printed+3000]).decode('utf-8', 'replace')
        print("SERIAL[t=%.1f]: %s" % (t, chunk.replace('\r', '')))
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
    print("MON_SENDKEY %s at t=%.2f" % (k, time.time()-t0)); sys.stdout.flush()

def serwrite(b, label):
    ser.sendall(b)
    print("SER_WRITE %r (%s) at t=%.2f" % (b, label, time.time()-t0)); sys.stdout.flush()

def shot(i):
    mon.sendall(("screendump /tmp/qv/f%02d.ppm\n" % i).encode())
    time.sleep(0.7)
    mdrain()

# stage1 pass
while time.time() - t0 < 1.5:
    sdrain(); time.sleep(0.1)
sendkey("spc")

# wait for menu
menu_t = None
while time.time() - t0 < 20:
    sdrain(); time.sleep(0.15)
    if b"Auto-boot shell in" in sbuf:
        menu_t = time.time() - t0
        break
print("MENU_AT t=%.2f" % (menu_t or -1)); sys.stdout.flush()

# PS/2 'j' stop timer + move down
sendkey("j")
while time.time() - t0 < (menu_t or 3) + 2.5:
    sdrain(); time.sleep(0.15)

# serial keyboard test: 'k' should move back up if COM1 input works
serwrite(b"k", "serial-k-up-test")
while time.time() - t0 < (menu_t or 3) + 5.5:
    sdrain(); time.sleep(0.15)

# serial trigger: '3' = Network Boot (TFTP)
serwrite(b"3", "serial-3-netboot-trigger")
while time.time() - t0 < (menu_t or 3) + 9.5:
    sdrain(); time.sleep(0.15)

# fallback PS/2 trigger
sendkey("3")
end = time.time() + 40
i = 0
while time.time() < end:
    sdrain(); time.sleep(0.2)
    if int(time.time() - t0) % 5 == 0:
        pass
for j in range(8):
    shot(j + 1)
    print("SHOT f%02d t=%.0f sersize=%d" % (j + 1, time.time()-t0, len(sbuf)))
    for _ in range(15):
        sdrain(); time.sleep(0.2)
sdrain()
print("FINAL sersize=%d" % len(sbuf))
ser.close()
try: mon.sendall(b"quit\n")
except Exception: pass
mon.close()
PY

[ -f /tmp/qv/qemu.pid ] && kill "$(cat /tmp/qv/qemu.pid)" 2>/dev/null
pkill -f "^qemu-system-x86_64" 2>/dev/null
for f in /tmp/qv/f*.ppm; do
  [ -f "$f" ] && convert "$f" "${f%.ppm}.png" 2>/dev/null
done
echo SCRIPT_DONE
