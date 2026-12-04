#!/usr/bin/env python3
"""把 MBR 镜像(五分区布局)改写成 GPT 表: 保护 MBR + GPT 头 + 分区项。
   system 必须排在第一个, bootloader 会取 GPT 第一项作为内核分区。"""
import struct, zlib, sys

SYSTEM = bytes([0xDA,0xD0,0xD0,0xD0,0,0,0x40,0,0x80,0,0,0,0,0,0,1])
DONFS  = bytes([0xDB,0xD0,0xD0,0xD0,0,0,0x40,0,0x80,0,0,0,0,0,0,1])
EXFAT  = bytes([0xA2,0xA0,0xD0,0xEB,0xE5,0xB9,0x33,0x44,0x87,0xC0,0x68,0xB6,0xB7,0x26,0x99,0xC7])
GUI    = bytes([0xDC,0xD0,0xD0,0xD0,0,0,0x40,0,0x80,0,0,0,0,0,0,1])
BOOT   = bytes([0xDD,0xD0,0xD0,0xD0,0,0,0x40,0,0x80,0,0,0,0,0,0,1])

src, dst = sys.argv[1], sys.argv[2]
img = bytearray(open(src, "rb").read())
total = len(img) // 512

parts = [
    (SYSTEM, 64,    64 + 128 - 1,          "system"),
    (DONFS,  192,   8192 - 1,              "donfs"),
    (EXFAT,  8192,  20480 - 1,             "exfat"),
    (GUI,    20480, 24576 - 1,             "guiloader"),
    (BOOT,   24576, total - 1,             "boot"),
]

# 保护 MBR
img[446:462] = b"\x00\xFE\xFF\xFF\xEE\xFE\xFF\xFF" + struct.pack("<II", 1, total - 1)
img[510], img[511] = 0x55, 0xAA

# GPT 分区项 @ LBA2
tbl = bytearray(128 * 128)
for i, (guid, first, last, name) in enumerate(parts):
    o = i * 128
    tbl[o:o+16] = guid
    tbl[o+16:o+32] = guid
    struct.pack_into("<Q", tbl, o + 32, first)
    struct.pack_into("<Q", tbl, o + 40, last)
    nm = name.encode("utf-16-le")
    tbl[o+56:o+56+len(nm)] = nm

hdr = bytearray(512)
hdr[0:8] = b"EFI PART"
struct.pack_into("<I", hdr, 8, 0x10000)
struct.pack_into("<I", hdr, 12, 92)
struct.pack_into("<Q", hdr, 24, 1)
struct.pack_into("<Q", hdr, 32, total - 1)
struct.pack_into("<Q", hdr, 40, 2)
struct.pack_into("<I", hdr, 56, len(parts))
struct.pack_into("<I", hdr, 60, 128)
struct.pack_into("<I", hdr, 88, zlib.crc32(bytes(tbl)) & 0xFFFFFFFF)
struct.pack_into("<I", hdr, 16, zlib.crc32(bytes(hdr[:92])) & 0xFFFFFFFF)

img[512:1024] = bytes(hdr)
img[1024:1024 + len(tbl)] = bytes(tbl)
open(dst, "wb").write(bytes(img))
print("gpt: %s -> %s (%d entries: %s)" % (src, dst, len(parts),
      " ".join(p[3] for p in parts)))
