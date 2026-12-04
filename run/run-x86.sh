#!/usr/bin/env bash
# 启动 DONOS (x86_64): 软盘镜像引导, VGA 文本界面 + PS/2 键盘
# 关掉窗口 = 关机; Ctrl-A X 无法退出 (没有 monitor), 直接关窗口即可
set -e
cd "$(dirname "$0")/.."
exec qemu-system-x86_64 \
    -drive format=raw,if=floppy,file=out/donos-x86.img \
    -m 256 -no-reboot "$@"
