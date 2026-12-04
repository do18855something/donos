#!/usr/bin/env python3
"""通过 QMP 向 QEMU 发送 human-monitor 命令 (读内存 / 截图 / 按键)。"""
import socket, json, sys, time

path = sys.argv[1]
cmds = sys.argv[2:]

s = socket.socket(socket.AF_UNIX)
s.connect(path)

def rd():
    data = b''
    while b'\n' not in data:
        chunk = s.recv(65536)
        if not chunk:
            break
        data += chunk
    line = data.split(b'\n')[0]
    try:
        return json.loads(line)
    except Exception:
        return {"raw": line.decode(errors='replace')}

rd()                                  # greeting
s.sendall(json.dumps({"execute": "qmp_capabilities"}).encode() + b'\n')
rd()
for c in cmds:
    s.sendall(json.dumps({"execute": "human-monitor-command",
                          "arguments": {"command-line": c}}).encode() + b'\n')
    r = rd()
    print(r.get("return", r))
    time.sleep(0.1)
