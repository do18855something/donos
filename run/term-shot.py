#!/usr/bin/env python3
"""把 DONOS (arm64) 的串口终端输出用 pyte 渲染成 PNG 截图。

  python3 run/term-shot.py out/shot-arm.png "dir" "catch"
"""
import os, socket, subprocess, sys, time

import pyte
from PIL import Image, ImageDraw, ImageFont

PNG = sys.argv[1]
CMDS = sys.argv[2:]
PORT = 4546
ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
FONT = "/usr/share/fonts/truetype/dejavu/DejaVuSansMono.ttf"


def main():
    proc = subprocess.Popen([
        "qemu-system-aarch64", "-M", "virt", "-accel", "tcg", "-cpu", "cortex-a53",
        "-m", "512", "-kernel", "%s/out/donos-arm64.elf" % ROOT,
        "-display", "none", "-serial", "tcp:127.0.0.1:%d,server,nowait" % PORT,
        "-no-reboot",
    ], stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    screen = pyte.Screen(80, 25)
    stream = pyte.Stream(screen)
    try:
        time.sleep(2.5)
        s = socket.create_connection(("127.0.0.1", PORT), timeout=3)
        s.settimeout(0.4)
        data = b""
        try:
            while True:
                chunk = s.recv(65536)
                if not chunk:
                    break
                data += chunk
        except socket.timeout:
            pass
        stream.feed(data.decode("utf-8", "replace"))
        for cmd in CMDS:
            s.sendall((cmd + "\r").encode())
            time.sleep(0.4)
            try:
                while True:
                    chunk = s.recv(65536)
                    if not chunk:
                        break
                    data += chunk
                    stream.feed(chunk.decode("utf-8", "replace"))
            except socket.timeout:
                pass
        time.sleep(0.6)
        try:
            while True:
                chunk = s.recv(65536)
                if not chunk:
                    break
                stream.feed(chunk.decode("utf-8", "replace"))
        except socket.timeout:
            pass
        s.close()

        font = ImageFont.truetype(FONT, 16)
        cw, ch = font.getbbox("M")[2], 18
        W, H = cw * screen.columns + 16, ch * screen.lines + 16
        img = Image.new("RGB", (W, H), (0, 0, 0))
        d = ImageDraw.Draw(img)
        for y in range(screen.lines):
            line = screen.display[y]
            d.text((8, 8 + y * ch), line, font=font, fill=(200, 200, 200))
        # 光标
        if screen.cursor.hidden is False:
            cx = 8 + screen.cursor.x * cw
            cy = 8 + screen.cursor.y * ch
            d.rectangle([cx, cy + ch - 3, cx + cw - 1, cy + ch - 1], fill=(200, 200, 200))
        img.save(PNG)
        print("saved", PNG, img.size, "cursor_hidden=", screen.cursor.hidden)
    finally:
        proc.terminate()
        try:
            proc.wait(timeout=3)
        except Exception:
            proc.kill()


if __name__ == "__main__":
    main()
