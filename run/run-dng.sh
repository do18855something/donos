#!/usr/bin/env bash
# 用 donbootloader 从 dng 镜像启动 DONOS (x86_64)
set -e
cd "$(dirname "$0")/.."
exec qemu-system-x86_64 \
    -drive format=raw,if=floppy,file=out/donos.dng.img \
    -m 256 -no-reboot "$@"
