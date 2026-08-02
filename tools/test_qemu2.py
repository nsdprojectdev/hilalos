#!/usr/bin/env python3
"""QEMU test using -serial pty - find PTY from stderr."""
import subprocess, os, time, re, sys, select, termios, fcntl

def main():
    proc = subprocess.Popen(
        ['qemu-system-x86_64',
         '-machine', 'q35', '-m', '256M',
         '-drive', 'if=pflash,format=raw,readonly=on,file=/usr/share/OVMF/OVMF_CODE_4M.fd',
         '-drive', 'if=pflash,format=raw,file=/usr/share/OVMF/OVMF_VARS_4M.fd',
         '-drive', 'file=fat:rw:/tmp/hilal-fat,format=raw',
         '-display', 'none',
         '-serial', 'pty'],
        stdout=subprocess.PIPE, stderr=subprocess.PIPE, bufsize=0)

    pty_path = None
    start = time.time()
    while time.time() - start < 8:
        r, _, _ = select.select([proc.stdout], [], [], 0.5)
        if r:
            line = proc.stdout.readline().decode(errors='replace')
            print(f"QEMU: {line.strip()}")
            m = re.search(r'/dev/pts/\d+', line)
            if m:
                pty_path = m.group(0)
                break
        r, _, _ = select.select([proc.stderr], [], [], 0.01)
        if r:
            line = proc.stderr.readline().decode(errors='replace')
            print(f"QSTDERR: {line.strip()}")
            m = re.search(r'/dev/pts/\d+', line)
            if m:
                pty_path = m.group(0)
                break

    if not pty_path:
        print("No PTY found")
        # Try to read remaining
        for fd, name in [(proc.stdout, 'stdout'), (proc.stderr, 'stderr')]:
            try:
                r, _, _ = select.select([fd], [], [], 0.5)
                if r:
                    data = fd.read(4096)
                    print(f"{name}: {data.decode(errors='replace')[:200]}")
            except: pass
        proc.terminate()
        return 1

    print(f"PTY: {pty_path}")

    # Open PTY slave
    fd = os.open(pty_path, os.O_RDWR)
    t = termios.tcgetattr(fd)
    t[3] = t[3] & ~(termios.ECHO | termios.ICANON | termios.ISIG)
    termios.tcsetattr(fd, termios.TCSANOW, t)
    fl = fcntl.fcntl(fd, fcntl.F_GETFL)
    fcntl.fcntl(fd, fcntl.F_SETFL, fl | os.O_NONBLOCK)

    def read_pty(timeout=2):
        data = b''
        deadline = time.time() + timeout
        while time.time() < deadline:
            r, _, _ = select.select([fd], [], [], 0.2)
            if r:
                try:
                    d = os.read(fd, 65536)
                    if d: data += d
                except: break
            else:
                if data: break
        return data

    # Wait for boot
    print("Booting...")
    time.sleep(8)
    boot = read_pty(2)
    boot_text = boot.decode(errors='replace')
    print("Boot output:")
    for line in boot_text.split('\n'):
        line = line.strip()
        if line:
            print(f"  {line}")

    if 'hilal>' not in boot_text:
        print("CLI prompt not found in boot output")
        print(f"Total boot bytes: {len(boot)}")
        # Try reading more
        time.sleep(2)
        more = read_pty(2)
        more_text = more.decode(errors='replace')
        for line in more_text.split('\n'):
            line = line.strip()
            if line:
                print(f"  +{line}")
        proc.terminate()
        os.close(fd)
        return 1

    print("\nRunning commands...")

    commands = [
        ("help", None),
        ("ls", None),
        ("cat hilal.txt", "HilalOS"),
        ("ps", None),
        ("counter", None),
        ("tick", None),
        ("free", None),
    ]

    for cmd, _ in commands:
        os.write(fd, (cmd + "\r\n").encode())
        time.sleep(1)
        resp = read_pty(1)
        resp_text = resp.decode(errors='replace')
        # Remove ANSI esc
        resp_text = re.sub(r'\x1b\[[0-9;]*[a-zA-Z]', '', resp_text)
        resp_text = re.sub(r'\x1b\]', '', resp_text)
        for line in resp_text.split('\n'):
            line = line.strip()
            if line and not line.startswith('\x1b'):
                print(f"[{cmd}] {line}")

    proc.terminate()
    os.close(fd)
    return 0

if __name__ == '__main__':
    sys.exit(main())
