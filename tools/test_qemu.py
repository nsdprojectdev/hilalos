#!/usr/bin/env python3
"""Automated QEMU test harness for HilalOS."""
import subprocess, os, time, re, sys, select, termios, signal, fcntl

PTY_PATH = "/tmp/hilal_test_pty"

def main():
    # Create a pseudo-terminal using pty module
    import pty as ptymod
    master_fd, slave_fd = ptymod.openpty()

    proc = subprocess.Popen(
        ['qemu-system-x86_64',
         '-machine', 'q35', '-m', '256M',
         '-drive', 'if=pflash,format=raw,readonly=on,file=/usr/share/OVMF/OVMF_CODE_4M.fd',
         '-drive', 'if=pflash,format=raw,file=/usr/share/OVMF/OVMF_VARS_4M.fd',
         '-drive', 'file=fat:rw:/tmp/hilal-fat,format=raw',
         '-display', 'none',
         '-serial', f'/dev/tty'],
        stdin=slave_fd, stdout=slave_fd, stderr=subprocess.PIPE,
        close_fds=True, pass_fds=(slave_fd,))
    os.close(slave_fd)

    # Set master to raw mode
    t = termios.tcgetattr(master_fd)
    t[3] = t[3] & ~(termios.ECHO | termios.ICANON | termios.ISIG)
    termios.tcsetattr(master_fd, termios.TCSANOW, t)

    # Non-blocking
    fl = fcntl.fcntl(master_fd, fcntl.F_GETFL)
    fcntl.fcntl(master_fd, fcntl.F_SETFL, fl | os.O_NONBLOCK)

    def read_all(timeout=1):
        data = b''
        deadline = time.time() + timeout
        while time.time() < deadline:
            r, _, _ = select.select([master_fd], [], [], 0.1)
            if r:
                try:
                    d = os.read(master_fd, 4096)
                    if d: data += d
                except: break
            else:
                if data: break
        return data

    # Wait for boot
    print("Booting...")
    time.sleep(6)
    boot = read_all(2)
    boot_text = boot.decode(errors='replace')
    for line in boot_text.split('\n'):
        line = line.strip()
        if line:
            print(f"  {line}")

    if 'hilal>' not in boot_text:
        print("ERROR: CLI prompt not found!")
        print("Boot output:", boot_text[:500])
        proc.terminate()
        return 1

    print("\nCLI ready. Running commands...")

    commands = [
        ("help", "Commands"),
        ("ls", "hilal.txt"),
        ("cat hilal.txt", "HilalOS"),
        ("ps", "PID"),
        ("counter", "demo"),
        ("tick", "Timer"),
        ("free", "Free"),
        ("version", "v0.1"),
        ("hilalinfo", "HilalOS"),
    ]

    passed = 0
    failed = 0

    for cmd, expected in commands:
        os.write(master_fd, (cmd + "\r\n").encode())
        time.sleep(1.5)
        resp = read_all(1)
        resp_text = resp.decode(errors='replace')
        # Clean up ANSI escape codes
        resp_text = re.sub(r'\x1b\[[0-9;]*[a-zA-Z]', '', resp_text)
        resp_text = re.sub(r'\x1b\[[0-9;]*[a-zA-Z]', '', resp_text)
        resp_text = re.sub(r'\x1b\]', '', resp_text)
        lines = [l.strip() for l in resp_text.split('\n') if l.strip()]

        found = False
        for line in lines:
            if expected.lower() in line.lower():
                found = True
                break

        status = "PASS" if found else "FAIL"
        if found:
            passed += 1
        else:
            failed += 1
            print(f"  [{status}] {cmd} (expected '{expected}')\n    Response: {lines[:3]}")

    print(f"\nResults: {passed} passed, {failed} failed out of {len(commands)}")
    proc.terminate()
    os.close(master_fd)
    return 0 if failed == 0 else 1

if __name__ == '__main__':
    sys.exit(main())
