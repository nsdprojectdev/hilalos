#!/bin/bash
set -u
SRC=/home/nsd/hilal_backups/hilalos_p53kbd.img
IMG=/tmp/qv/p53.img
cp -f "$SRC" "$IMG"
pkill -f "^qemu-system-x86_64" 2>/dev/null
sleep 0.5
rm -f /tmp/qv/p53mon.sock /tmp/qv/p53.sock /tmp/qv/qemu.pid /tmp/qv/g*.ppm /tmp/qv/g*.png

qemu-system-x86_64 \
  -drive file="$IMG",format=raw,cache=none \
  -display none -m 512 \
  -serial unix:/tmp/qv/p53.sock,server,nowait \
  -monitor unix:/tmp/qv/p53mon.sock,server,nowait \
  -netdev user,id=n0 -device e1000,netdev=n0 \
  -pidfile /tmp/qv/qemu.pid -daemonize >/tmp/qv/qemu.err 2>&1
echo "QEMU_LAUNCH_RC=$?"

python3 - <<'PY'
import socket, time, sys

t0 = time.time()
KEY = ["TFTP: blk", "[boot]", "bad HBO", "jumping", "rejected",
       "hilal>", "Auto-boot", "GUI", "gui", "fail", "Fail", "error", "Err"]

lf = None
try:
    lf = open('/home/nsd/tftp.log', 'rb')
    lf.seek(0, 2)
except Exception as e:
    print("tftp.log open fail:", e)

def logtail():
    if not lf: return
    try:
        d = lf.read()
    except Exception:
        return
    if not d: return
    for ln in d.decode('utf-8', 'replace').splitlines():
        print("TFTPLOG[t=%.0f]: %s" % (time.time() - t0, ln))
    sys.stdout.flush()

ser = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
ser.settimeout(5)
ser.connect('/tmp/qv/p53.sock')
ser.setblocking(False)
sbuf = bytearray()
printed = 0
last_blk = 0
def sdrain():
    global printed, last_blk
    try:
        while True:
            d = ser.recv(65536)
            if not d: break
            sbuf.extend(d)
    except BlockingIOError: pass
    except Exception: pass
    if len(sbuf) > printed:
        chunk = bytes(sbuf[printed:len(sbuf)]).decode('utf-8', 'replace')
        printed = len(sbuf)
        for ln in chunk.replace('\r', '').split('\n'):
            if not ln.strip(): continue
            if ln.startswith("TFTP: blk"):
                try: last_blk = int(ln.split()[2])
                except Exception: pass
                if last_blk % 20 == 0 or last_blk < 3:
                    print("SERIAL[t=%.0f]: %s" % (time.time() - t0, ln))
            elif any(k in ln for k in KEY):
                print("SERIAL[t=%.0f]: %s" % (time.time() - t0, ln))
        sys.stdout.flush()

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
    print("MON_SENDKEY %s at t=%.2f" % (k, time.time() - t0)); sys.stdout.flush()
def shot(i):
    mon.sendall(("screendump /tmp/qv/g%02d.ppm\n" % i).encode())
    time.sleep(0.7); mdrain()

while time.time() - t0 < 1.5:
    sdrain(); time.sleep(0.1)
sendkey("spc")

menu_t = None
while time.time() - t0 < 20:
    sdrain(); time.sleep(0.15)
    if b"Auto-boot shell in" in sbuf:
        menu_t = time.time() - t0
        break
print("MENU_AT t=%.2f" % (menu_t or -1)); sys.stdout.flush()
sendkey("3")
print("NETBOOT_TRIGGERED"); sys.stdout.flush()

chained = False
end = time.time() + 230
while time.time() < end:
    sdrain(); mdrain(); logtail()
    if not chained and (b"jumping" in sbuf or b"[gui]" in sbuf):
        chained = True
        print("CHAINED_OR_GUI at t=%.0f" % (time.time() - t0)); sys.stdout.flush()
        end = time.time() + 15
    time.sleep(0.25)

for i in range(3):
    shot(i + 1)
    print("SHOT g%02d t=%.0f sersize=%d last_blk=%d" % (i + 1, time.time() - t0, len(sbuf), last_blk))
    for _ in range(12):
        sdrain(); time.sleep(0.2)
sdrain(); logtail()
print("FINAL sersize=%d last_blk=%d" % (len(sbuf), last_blk))
if lf: lf.close()
ser.close()
try: mon.sendall(b"quit\n")
except Exception: pass
mon.close()
PY

[ -f /tmp/qv/qemu.pid ] && kill "$(cat /tmp/qv/qemu.pid)" 2>/dev/null
pkill -f "^qemu-system-x86_64" 2>/dev/null
for f in /tmp/qv/g*.ppm; do
  [ -f "$f" ] && convert "$f" "${f%.ppm}.png" 2>/dev/null
done
echo SCRIPT_DONE
