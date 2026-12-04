#!/usr/bin/env python3
"""测量 DONOS 从 QEMU 进程启动到出现 "donos>" 提示符的时间。

  python3 run/boot-time.py iso
  python3 run/boot-time.py dng
  python3 run/boot-time.py arm
"""
import os, socket, subprocess, sys, time

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
MODE = sys.argv[1] if len(sys.argv) > 1 else "iso"
PORT = 4600
QMP = "/tmp/donos-boottime-qmp.sock"
if os.path.exists(QMP):
    os.unlink(QMP)

if MODE == "iso":
    cmd = ["qemu-system-x86_64", "-cdrom", ROOT + "/out/donos-dng.iso", "-boot", "d",
           "-display", "none", "-serial", "tcp:127.0.0.1:%d,server,nowait" % PORT,
           "-m", "256", "-no-reboot"]
elif MODE == "dng":
    cmd = ["qemu-system-x86_64", "-drive", "format=raw,if=floppy,file=" + ROOT + "/out/donos.dng",
           "-display", "none", "-serial", "tcp:127.0.0.1:%d,server,nowait" % PORT,
           "-m", "256", "-no-reboot"]
elif MODE == "img":
    cmd = ["qemu-system-x86_64", "-drive", "format=raw,if=floppy,file=" + ROOT + "/out/donos-x86.img",
           "-display", "none", "-serial", "tcp:127.0.0.1:%d,server,nowait" % PORT,
           "-m", "256", "-no-reboot"]
else:
    cmd = ["qemu-system-aarch64", "-M", "virt", "-accel", "tcg", "-cpu", "cortex-a53",
           "-m", "512", "-kernel", ROOT + "/out/donos-arm64.elf",
           "-display", "none", "-serial", "tcp:127.0.0.1:%d,server,nowait" % PORT,
           "-no-reboot"]

t0 = time.time()
proc = subprocess.Popen(cmd, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
buf = b""
seen = None
try:
    while time.time() - t0 < 15:
        try:
            s = socket.create_connection(("127.0.0.1", PORT), timeout=0.2)
            break
        except OSError:
            time.sleep(0.02)
    else:
        print("serial port never came up")
        sys.exit(1)
    s.settimeout(0.2)
    while time.time() - t0 < 15:
        try:
            chunk = s.recv(4096)
        except socket.timeout:
            continue
        if not chunk:
            break
        buf += chunk
        if b"donos>" in buf:
            seen = time.time() - t0
            break
    s.close()
finally:
    proc.terminate()
    try:
        proc.wait(timeout=3)
    except Exception:
        proc.kill()

if seen is None:
    print("boot did not reach prompt; captured: %r" % buf[:200])
    sys.exit(1)
print("%-4s boot -> prompt: %.2f s" % (MODE, seen))
