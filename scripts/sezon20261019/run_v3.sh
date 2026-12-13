#!/bin/bash
set -u
IMG=/tmp/qv/v3test.img
CNT_OFF=$((639*512))
echo "BASLANGIC sayac: $(xxd -s $CNT_OFF -l 1 -p "$IMG")"

run_one() {
  local label="$1" total="$2"; shift 2
  pkill -f "^qemu-system-x86_64" 2>/dev/null; sleep 0.5
  rm -f /tmp/qv/p53mon.sock /tmp/qv/p53.sock /tmp/qv/qemu.pid
  qemu-system-x86_64 \
    -drive file="$IMG",format=raw,cache=none \
    -display none -m 512 \
    -serial unix:/tmp/qv/p53.sock,server,nowait \
    -monitor unix:/tmp/qv/p53mon.sock,server,nowait \
    -netdev user,id=n0 -device e1000,netdev=n0 \
    -pidfile /tmp/qv/qemu.pid -daemonize >/tmp/qv/qemu.err 2>&1
  python3 - "$label" "$total" "$@" <<'PY'
import socket, time, sys
label, total = sys.argv[1], float(sys.argv[2])
shots = [float(x) for x in sys.argv[3:]]
t0 = time.time()
ser = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM); ser.settimeout(5)
ser.connect('/tmp/qv/p53.sock'); ser.setblocking(False)
sbuf = bytearray(); printed = 0
mon = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM); mon.settimeout(10)
mon.connect('/tmp/qv/p53mon.sock'); mon.setblocking(False)
def mdrain():
    try:
        while True:
            d = mon.recv(65536)
            if not d: break
    except BlockingIOError: pass
    except Exception: pass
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
        print("[%s] SER t=%.1f: %s" % (label, time.time()-t0,
              bytes(sbuf[printed:]).decode('utf-8','replace').replace('\r','')))
        sys.stdout.flush(); printed = len(sbuf)
idx = 0
for m in shots + [total]:
    while time.time() - t0 < m:
        sdrain(); mdrain(); time.sleep(0.15)
    mdrain()
    idx += 1
    fn = "/tmp/qv/%s_%02d.ppm" % (label, idx)
    mon.sendall(("screendump %s\n" % fn).encode()); time.sleep(0.6); mdrain()
    print("[%s] SHOT %s t=%.0f sersize=%d" % (label, fn, time.time()-t0, len(sbuf)))
    if m == total: break
ser.close()
try: mon.sendall(b"quit\n")
except Exception: pass
mon.close()
PY
  [ -f /tmp/qv/qemu.pid ] && kill "$(cat /tmp/qv/qemu.pid)" 2>/dev/null
  pkill -f "^qemu-system-x86_64" 2>/dev/null
  sleep 0.5
  echo ">> $label SONRASI sayac: $(xxd -s $CNT_OFF -l 1 -p "$IMG")"
}

run_one v3 48 12 22 32 42
#run_one r2
for f in /tmp/qv/v3_*.ppm; do
  [ -f "$f" ] && convert "$f" "${f%.ppm}.png" 2>/dev/null
done
echo SCRIPT_DONE
