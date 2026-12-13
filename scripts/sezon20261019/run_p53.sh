#!/bin/bash
set -u
IMG=/home/nsd/hilal_backups/hilalos_p53kbd.img
mkdir -p /tmp/qv/srv
cp -f /tmp/tftp/boot.hbo /tmp/qv/srv/boot.hbo
pkill -f "^qemu-system-x86_64" 2>/dev/null
sleep 0.5
rm -f /tmp/qv/p53.sock /tmp/qv/p53mon.sock /tmp/qv/qemu.pid

qemu-system-x86_64 -drive file="$IMG",format=raw,cache=none -display none -m 512 \
  -serial unix:/tmp/qv/p53.sock,server,nowait \
  -monitor unix:/tmp/qv/p53mon.sock,server,nowait \
  -netdev user,id=n0,tftp=/tmp/qv/srv -device e1000,netdev=n0 \
  -pidfile /tmp/qv/qemu.pid -daemonize >/tmp/qv/qemu.err 2>&1
echo "QEMU_LAUNCH_RC=$?"
sleep 1
if [ ! -S /tmp/qv/p53.sock ]; then echo NO_SOCKET; cat /tmp/qv/qemu.err; fi

python3 - <<'PY'
import socket, time, sys
s = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
s.settimeout(15)
ok = False
for i in range(20):
    try:
        s.connect('/tmp/qv/p53.sock'); ok = True; break
    except OSError:
        time.sleep(0.5)
if not ok:
    print("CONNECT_FAIL"); sys.exit(1)
s.setblocking(False)
buf = bytearray()
def drain():
    try:
        while True:
            d = s.recv(65536)
            if not d: break
            buf.extend(d)
    except BlockingIOError: pass
    except Exception: pass
def phase(title, seconds, send=None, send_at=None):
    global buf
    t0 = time.time(); sent = send is None
    while time.time() - t0 < seconds:
        drain()
        if send is not None and not sent and (time.time() - t0) >= send_at:
            s.sendall(send); sent = True
        time.sleep(0.15)
    drain()
    print("=== %s ===" % title)
    sys.stdout.buffer.write(bytes(buf[-2800:]))
    sys.stdout.flush()
    print()
    buf = bytearray()
phase("PHASE1 boot->menu (9s)", 9)
phase("PHASE2 after key '2' (10s)", 10, send=b"2", send_at=0)
phase("PHASE3 after 'j'+Enter (8s)", 8, send=b"j\r", send_at=0)
s.close()
PY

[ -f /tmp/qv/qemu.pid ] && kill "$(cat /tmp/qv/qemu.pid)" 2>/dev/null
pkill -f "^qemu-system-x86_64" 2>/dev/null
echo "--- qemu stderr (varsa):"
cat /tmp/qv/qemu.err 2>/dev/null
echo SCRIPT_DONE
