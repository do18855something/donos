#!/usr/bin/env python3
"""DONOS 镜像构建

模式:
  默认     1.44 MiB 软盘镜像: MBR + system + donfs
  --install system 分区 only（安装介质）
  --hd      16 MiB: system + donfs + exfat
  --five    24 MiB: system + donfs + guiloader + boot（4 个主分区, MBR 上限）
"""
import argparse
import struct
import sys

IMG_SIZE = 1474560
SYSTEM_LBA, SYSTEM_SECS = 64, 512

HD_SIZE = 16 * 1024 * 1024
HD_DONFS_LBA = 192
HD_EXFAT_LBA = 8192

FIVE_SIZE = 24 * 1024 * 1024
FIVE_DONFS_LBA = 576
FIVE_GUI_LBA = 8576
FIVE_BOOT_LBA = 12672


def put32(b, off, v):
    b[off:off + 4] = struct.pack("<I", v)


def part(img, idx, ptype, lba, secs, bootable=False):
    e = 446 + idx * 16
    img[e] = 0x80 if bootable else 0x00
    img[e + 1:e + 4] = b"\xFE\xFF\xFF"
    img[e + 4] = ptype
    img[e + 5:e + 8] = b"\xFE\xFF\xFF"
    put32(img, e + 8, lba)
    put32(img, e + 12, secs)


FULL_SIZE = 88 * 1024 * 1024
FULL_EXT_LBA = 12672
FULL_LOGICAL = [("donosservice", 0xDE), ("ssd", 0xDF), ("ddr", 0xE0),
                ("app", 0xE1), ("log", 0xE2), ("swap", 0xE3), ("cache", 0xE4),
                ("windowsplus", 0xE5), ("media", 0xE6), ("music", 0xE7),
                ("documents", 0xE8),
                # --- 新增 10 个分区 (v0.7.0) ---
                ("workspace", 0xEA), ("backup", 0xEB), ("tmp", 0xEC),
                ("vm", 0xED), ("games", 0xEE), ("iso", 0xEF),
                ("archive", 0xF0), ("share", 0x07), ("devtools", 0xF2),
                ("recovery", 0xF3)]
LOGICAL_SECS = 4096
EXFAT_LBA = 0
EXFAT_SECS = 0


def ebr_build(img, ext_lba):
    """在扩展分区里建 EBR 链; share 分区给 4 MiB (exFAT 最小要求), 其余 2 MiB"""
    global EXFAT_LBA, EXFAT_SECS
    SIZES = {"share": 8192}
    offset = 1                      # 相对扩展分区起始
    for i, (name, ptype) in enumerate(FULL_LOGICAL):
        secs = SIZES.get(name, LOGICAL_SECS)
        ebr = bytearray(512)
        e = 446
        ebr[e] = 0x00; ebr[e+1:e+4] = b"\xFE\xFF\xFF"; ebr[e+4] = ptype
        ebr[e+5:e+8] = b"\xFE\xFF\xFF"
        put32(ebr, e+8, 1)
        put32(ebr, e+12, secs)
        if name == "share":
            EXFAT_LBA = ext_lba + offset
            EXFAT_SECS = secs
        # 下一个 EBR 指针 (相对扩展分区起始)
        if i + 1 < len(FULL_LOGICAL):
            nxt = offset + secs
            e2 = 446 + 16
            ebr[e2] = 0x00; ebr[e2+1:e2+4] = b"\xFE\xFF\xFF"; ebr[e2+4] = 0x05
            ebr[e2+5:e2+8] = b"\xFE\xFF\xFF"
            put32(ebr, e2+8, nxt)
            put32(ebr, e2+12, SIZES.get(FULL_LOGICAL[i+1][0], LOGICAL_SECS))
        ebr[510], ebr[511] = 0x55, 0xAA
        off = (ext_lba + offset - 1) * 512
        img[off:off+512] = bytes(ebr)
        offset += secs + 1


def gpt_build(img, img_size, parts):
    """在镜像上建 GPT: 保护 MBR + GPT 头(LBA1) + 分区项(LBA2)"""
    import zlib
    total = img_size // 512
    # 保护 MBR
    e = 446
    img[e] = 0x00; img[e+1:e+4] = b"\xFE\xFF\xFF"; img[e+4] = 0xEE
    img[e+5:e+8] = b"\xFE\xFF\xFF"
    put32(img, e+8, 1); put32(img, e+12, total - 1)
    img[510], img[511] = 0x55, 0xAA
    # 分区项
    tbl = bytearray(128 * 128)
    for i, (guid, first, last, name) in enumerate(parts):
        o = i * 128
        tbl[o:o+16] = guid
        tbl[o+16:o+32] = guid
        struct.pack_into("<Q", tbl, o + 32, first)
        struct.pack_into("<Q", tbl, o + 40, last)
        nm = name.encode("utf-16-le")
        tbl[o+56:o+56+len(nm)] = nm
    # GPT 头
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
    img[1024:1024+len(tbl)] = bytes(tbl)


SYSTEM_GUID = bytes([0xDA,0xD0,0xD0,0xD0,0,0,0x40,0,0x80,0,0,0,0,0,0,1])
DONFS_GUID  = bytes([0xDB,0xD0,0xD0,0xD0,0,0,0x40,0,0x80,0,0,0,0,0,0,1])
GUI_GUID    = bytes([0xDC,0xD0,0xD0,0xD0,0,0,0x40,0,0x80,0,0,0,0,0,0,1])

def build(args):
    boot = open(args.bootloader, "rb").read()
    kernel = open(args.kernel, "rb").read()
    stage2 = open(args.stage2, "rb").read() if args.stage2 else b""
    if len(boot) != 446:
        sys.exit("bootloader must be exactly 446 bytes (MBR table at 446)")

    if args.full:
        img_size = FULL_SIZE
    elif args.five:
        img_size = FIVE_SIZE
    elif args.hd:
        img_size = HD_SIZE
    else:
        img_size = IMG_SIZE

    img = bytearray(img_size)
    img[0:446] = boot
    if stage2:
        img[SYSTEM_LBA*512:SYSTEM_LBA*512 + len(stage2)] = stage2

    # 分区 1: system (内核)
    part(img, 0, 0xDA, SYSTEM_LBA, SYSTEM_SECS, bootable=True)
    off = (SYSTEM_LBA + (16 if stage2 else 0)) * 512
    img[off:off + len(kernel)] = kernel

    if args.install:
        img[510], img[511] = 0x55, 0xAA
        open(args.out, "wb").write(bytes(img))
        print("built %s (install media, system only)" % args.out)
        print("  ==> %s (安装介质: 只有 system 分区)" % args.out)
        return

    if args.full:
        part(img, 1, 0xDB, FIVE_DONFS_LBA, FIVE_GUI_LBA - FIVE_DONFS_LBA)
        part(img, 2, 0xE9, FIVE_GUI_LBA, 4096)   # all-stage 引导分区
        part(img, 3, 0x05, FIVE_GUI_LBA + 4096, img_size // 512 - (FIVE_GUI_LBA + 4096))
        ebr_build(img, FIVE_GUI_LBA + 4096)
    elif args.five:
        part(img, 1, 0xDB, FIVE_DONFS_LBA, FIVE_GUI_LBA - FIVE_DONFS_LBA)
        part(img, 2, 0xDC, FIVE_GUI_LBA, FIVE_BOOT_LBA - FIVE_GUI_LBA)
        part(img, 3, 0xDD, FIVE_BOOT_LBA, img_size // 512 - FIVE_BOOT_LBA)
        svc = b"motd diskcheck shell installer\n"
        img[FIVE_BOOT_LBA * 512:FIVE_BOOT_LBA * 512 + len(svc)] = svc
    elif args.hd:
        part(img, 1, 0xDB, HD_DONFS_LBA, HD_EXFAT_LBA - HD_DONFS_LBA)
        part(img, 2, 0x07, HD_EXFAT_LBA, img_size // 512 - HD_EXFAT_LBA)
    else:
        part(img, 1, 0xDB, HD_DONFS_LBA, img_size // 512 - HD_DONFS_LBA)

    if args.gpt:
        parts = [
            (SYSTEM_GUID, SYSTEM_LBA, SYSTEM_LBA + SYSTEM_SECS - 1, "system"),
            (DONFS_GUID, FIVE_DONFS_LBA, FIVE_GUI_LBA - 1, "donfs"),
            (GUI_GUID, FIVE_GUI_LBA, img_size // 512 - 1, "guiloader"),
        ]
        gpt_build(img, img_size, parts)
    if args.full and EXFAT_LBA:
        import subprocess, tempfile, os
        with tempfile.TemporaryDirectory() as td:
            f = os.path.join(td, "x.img")
            with open(f, "wb") as fh:
                fh.truncate(EXFAT_SECS * 512)
            subprocess.run(["mkfs.exfat", "-L", "DONOSHARE", f], check=False,
                           stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
            if os.path.exists(f):
                data = open(f, "rb").read()
                off = EXFAT_LBA * 512
                img[off:off + len(data)] = data
                print("  exFAT: share @LBA %d, %d KiB" % (EXFAT_LBA, len(data) // 1024))

    if args.allstage and args.full:
        asb = open(args.allstage, "rb").read()
        asoff = FIVE_GUI_LBA * 512
        img[asoff:asoff + len(asb)] = asb
    img[510], img[511] = 0x55, 0xAA
    open(args.out, "wb").write(bytes(img))

    print("built %s (%d bytes)" % (args.out, len(img)))
    print("  system LBA %-5d %d sectors (kernel %d bytes)" % (SYSTEM_LBA, SYSTEM_SECS, len(kernel)))
    if args.five:
        print("  donfs     LBA %-5d %d sectors" % (FIVE_DONFS_LBA, FIVE_GUI_LBA - FIVE_DONFS_LBA))
        print("  guiloader LBA %-5d %d sectors" % (FIVE_GUI_LBA, FIVE_BOOT_LBA - FIVE_GUI_LBA))
        print("  boot      LBA %-5d %d sectors" % (FIVE_BOOT_LBA, img_size // 512 - FIVE_BOOT_LBA))
        print("  ==> %s (MTB: system 0xDA + donfs 0xDB + guiloader 0xDC + boot 0xDD)" % args.out)
    elif args.hd:
        print("  donfs  LBA %-5d %d sectors" % (HD_DONFS_LBA, HD_EXFAT_LBA - HD_DONFS_LBA))
        print("  exfat  LBA %-5d %d sectors" % (HD_EXFAT_LBA, img_size // 512 - HD_EXFAT_LBA))
    else:
        print("  donfs  LBA %-5d %d sectors" % (HD_DONFS_LBA, img_size // 512 - HD_DONFS_LBA))
        print("  ==> %s (MBR: system 0xDA + donfs 0xDB)" % args.out)


if __name__ == "__main__":
    ap = argparse.ArgumentParser()
    ap.add_argument("--bootloader", required=True)
    ap.add_argument("--kernel", required=True)
    ap.add_argument("--stage2", default="")
    ap.add_argument("--allstage", default="")
    ap.add_argument("--gpt", action="store_true")
    ap.add_argument("--out", required=True)
    ap.add_argument("--install", action="store_true")
    ap.add_argument("--hd", action="store_true", help="16 MiB: system + donfs + exfat")
    ap.add_argument("--five", action="store_true", help="24 MiB: system + donfs + guiloader + boot")
    ap.add_argument("--full", action="store_true", help="28 MiB: 4 主分区 + 扩展(donosservice/ssd/ddr)")
    build(ap.parse_args())
