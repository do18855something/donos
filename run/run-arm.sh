#!/usr/bin/env bash
# 启动 DONOS (arm64): QEMU virt + PL011 串口终端 (纯黑 + 闪烁光标)
# 直接在当前终端里输入命令; Ctrl-A X 退出 QEMU
set -e
cd "$(dirname "$0")/.."
exec qemu-system-aarch64 \
    -M virt -accel tcg -cpu cortex-a53 -m 512 \
    -kernel out/donos-arm64.elf \
    -nographic -no-reboot "$@"
