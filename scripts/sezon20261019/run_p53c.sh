#!/bin/bash
set -u
IMG=/home/nsd/hilal_backups/hilalos_p53kbd.img
pkill -f "^qemu-system-x86_64" 2>/dev/null
sleep 0.5
rm -f /tmp/qv/p53mon.sock /tmp/qv/p53.sock /tmp/qv/qemu.pid /tmp/qv/s[0-9].ppm /tmp/qv/s[0-9].png

qemu-system-x86_64 -drive file="$IMG",format=raw,cache=none -display none -m 512 \
  -serial unix:/tmp/qv/p53.sock,server,nowait \
  -monitor unix:/tmp/qv/p53mon.sock,server,nowait \
  -netdev user,id=n0,tftp=/tmp/qv/srv -device e1000,netdev=n0 \
  -pidfile /tmp/qv/qemu.pid -daemonize >/tmp/qv/qemu.err 2>&1
echo "QEMU_LAUNCH_RC=$?"

python3 - <<'PY'
import socket, time, sys
ser = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
ser.settimeout(5)
try:
    ser.connect('/tmp/qv/p53.sock')
except OSError as e:
    ser = None
    print("SER_CONNECT_FAIL", e)
if ser: ser.setblocking(False)
sbuf = bytearray()
def sdrain():
    if not ser: return
    try:
        while True:
            d = ser.recv(65536)
            if not d: break
            sbuf.extend(d)
    except BlockingIOError: pass
    except Exception: pass

mon = None
for i in range(20):
    try:
        mon = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
        mon.connect('/tmp/qv/p53mon.sock'); mon.setblocking(False); break
    except OSError:
        mon = None; time.sleep(0.5)
print("MON_OK" if mon else "MON_FAIL")
mbuf = bytearray()
def mdrain():
    if not mon: return
    try:
        while True:
            d = mon.recv(65536)
            if not d: break
            mbuf.extend(d)
    except BlockingIOError: pass
    except Exception: pass

def shot(name, i):
    if not mon: return
    mon.sendall(("screendump /tmp/qv/%s.ppm\n" % name).encode())
    time.sleep(1.0)
    mdrain()

t0 = time.time()
for i, m in enumerate([3, 12, 25, 45, 65]):
    while time.time() - t0 < m:
        sdrain(); mdrain(); time.sleep(0.15)
    shot("s%d" % (i+1), i)
    print("SHOT s%d at t=%.0fs" % (i+1, time.time()-t0))
sdrain(); mdrain()
print("=== SERIAL (%d bytes) ===" % len(sbuf))
sys.stdout.buffer.write(bytes(sbuf[-1500:]))
print()
if ser: ser.close()
if mon:
    try: mon.sendall(b"quit\n")
    except Exception: pass
    mon.close()
PY

[ -f /tmp/qv/qemu.pid ] && kill "$(cat /tmp/qv/qemu.pid)" 2>/dev/null
pkill -f "^qemu-system-x86_64" 2>/dev/null
for i in 1 2 3 4 5; do
  f=/tmp/qv/s$i
  if [ -f "$f.ppm" ]; then
    convert "$f.ppm" "$f.png" 2>/dev/null && echo "PNG: $f.png boyut=$(stat -c %s $f.png)"
  fi
done
echo SCRIPT_DONE
