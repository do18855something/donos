#!/usr/bin/env python3
"""DONOS 自动截图/测试工具

  python3 run/shot.py arm  out/shot-arm.png  "dir" "catch"
  python3 run/shot.py x86  out/shot-x86.png  "dir" "catch"

x86 通过 PS/2 键盘 (QMP sendkey) 输入; arm64 通过串口 (PL011) 输入。
"""
import json, os, socket, subprocess, sys, time

ARCH = sys.argv[1]
PNG = sys.argv[2]
CMDS = sys.argv[3:]
QMP = "/tmp/donos-%s-qmp.sock" % ARCH
SER = "/tmp/donos-%s-ser.log" % ARCH
PPM = "/tmp/donos-%s-shot.ppm" % ARCH
SER_TCP = 4545

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))


def qmp(cmds, wait=0.12):
    s = socket.socket(socket.AF_UNIX)
    s.connect(QMP)

    def rd():
        data = b''
        while b'\n' not in data:
            chunk = s.recv(65536)
            if not chunk:
                break
            data += chunk
        return json.loads(data.split(b'\n')[0])

    rd()
    s.sendall(b'{"execute":"qmp_capabilities"}\n')
    rd()
    out = []
    for c in cmds:
        s.sendall(json.dumps({"execute": "human-monitor-command",
                              "arguments": {"command-line": c}}).encode() + b'\n')
        out.append(rd().get("return"))
        time.sleep(wait)
    s.close()
    return out


def type_x86(cmd):
    keys = {" ": "spc", "-": "minus", ".": "dot", "/": "slash"}
    seq = []
    for ch in cmd:
        seq.append("sendkey " + keys.get(ch, ch))
    seq.append("sendkey ret")
    qmp(seq, 0.03)


def type_arm(cmd):
    s = socket.create_connection(("127.0.0.1", SER_TCP), timeout=3)
    time.sleep(0.05)
    s.sendall((cmd + "\r").encode())
    time.sleep(0.25)
    s.close()


def main():
    for p in (QMP, PPM):
        if os.path.exists(p):
            os.unlink(p)
    if ARCH == "x86":
        cmd = ["qemu-system-x86_64",
               "-drive", "format=raw,if=ide,file=%s/out/donos.dng" % ROOT,
               "-display", "vnc=127.0.0.1:9",
               "-serial", "file:" + SER,
               "-qmp", "unix:%s,server,nowait" % QMP,
               "-m", "256", "-no-reboot"]
    else:
        cmd = ["qemu-system-aarch64", "-M", "virt", "-cpu", "cortex-a53",
               "-m", "512", "-device", "ramfb",
               "-kernel", "%s/out/donos-arm64.elf" % ROOT,
               "-display", "vnc=127.0.0.1:9",
               "-serial", "tcp:127.0.0.1:%d,server,nowait" % SER_TCP,
               "-qmp", "unix:%s,server,nowait" % QMP,
               "-no-reboot"]
    proc = subprocess.Popen(cmd, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    try:
        time.sleep(3.0)
        for c in CMDS:
            if ARCH == "x86":
                type_x86(c)
            else:
                type_arm(c)
            time.sleep(0.3)
        print(qmp(["screendump " + PPM])[0] or "screendump ok")
        time.sleep(0.3)
        from PIL import Image
        im = Image.open(PPM).convert("RGB")
        im.save(PNG)
        print("saved %s  %dx%d  bg=%s" % (PNG, im.size[0], im.size[1], im.getpixel((im.size[0]-20, im.size[1]-20))))
    finally:
        proc.terminate()
        try:
            proc.wait(timeout=3)
        except Exception:
            proc.kill()


if __name__ == "__main__":
    main()
