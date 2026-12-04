#!/usr/bin/env python3
"""dngtool —— DONOS 镜像 (.dng) 打包 / 查看 / 解包

dng 是一个极简的容器格式，专为 donbootloader 快速启动设计：

  0x000  DngHeader (512 B)
  0x200  Section table (n * 32 B, 补零到 9216)
  0x2400 Kernel 段 (9216 = 18 个 512B 扇区, 保证落在磁道边界)
  ...    其它段 (resource / meta, 按需半挂载)

镜像放在磁盘 LBA 18 起 (donbootloader 占 LBA 0, LBA 1..17 保留),
这样 kernel 段的 LBA 永远是磁道起始, 引导器不需要做除法。

用法:
  dngtool.py build  --arch x86_64 --kernel out/kernel-x86-cd.flat --out out/donos.dng
  dngtool.py build  --arch arm64  --kernel out/donos-arm64.elf     --out out/donos-arm64.dng
  dngtool.py info   out/donos.dng
  dngtool.py unpack out/donos.dng --name kernel --out kernel.flat
"""
import argparse, json, struct, sys

MAGIC = b"DNG1"
VERSION = 1
ARCH = {"x86_64": 1, "arm64": 2}
ARCH_NAME = {1: "x86_64", 2: "arm64"}

HDR_SIZE = 512
TABLE_OFF = 0x100
TABLE_MAX = 8                        # 表放在 0x100, 8 * 32 = 256 字节, 常驻首个扇区之后
SECT_ALIGN = 9216                    # 18 个扇区 = 一个磁道 (磁盘引导用)
CD_ALIGN = 2048                      # ISO 的 AH=42h 按 2048 字节扇区读
STYPE = {"meta": 0, "kernel": 1, "resource": 2}
STYPE_NAME = {0: "meta", 1: "kernel", 2: "resource"}

HEADER = struct.Struct("<4sIIIIIII24s")    # 4 + 7*4 + 24 = 56 字节
SECTION = struct.Struct("<16sIIII")        # 32 字节


def pad_to(b, n):
    if len(b) % n:
        b += b"\x00" * (n - len(b) % n)
    return b


def build(args):
    kernel = open(args.kernel, "rb").read()
    arch = ARCH[args.arch]

    kalign = args.kernel_align
    sections = [{
        "name": "kernel",
        "offset": kalign,
        "size": len(kernel),
        "load": args.load,
        "type": STYPE["kernel"],
        "data": kernel,
    }]
    for i, path in enumerate(args.resource or []):
        data = open(path, "rb").read()
        sections.append({
            "name": ("res%d" % i).encode(),
            "size": len(data),
            "load": 0,
            "type": STYPE["resource"],
            "data": data,
        })

    # 依次排布偏移 (每段 512 对齐, kernel 强制磁道对齐)
    off = kalign
    for s in sections:
        align = kalign if s["type"] == STYPE["kernel"] else 512
        off = (off + align - 1) // align * align
        s["offset"] = off
        off += len(s["data"])
    total = off

    out = bytearray(total)
    if len(sections) > TABLE_MAX:
        sys.exit("too many sections (max %d)" % TABLE_MAX)
    table = b"".join(
        SECTION.pack(s["name"].encode()[:15].ljust(16, b"\x00"), s["offset"], s["size"], s["load"], s["type"])
        for s in sections
    )
    hdr = HEADER.pack(
        MAGIC, VERSION, arch, args.entry, len(sections),
        1 if args.bootable else 0,          # bit0 = 可引导
        TABLE_OFF, total, b"\x00" * 24,
    )
    out[0:len(hdr)] = hdr
    out[TABLE_OFF:TABLE_OFF + len(table)] = table
    for s in sections:
        out[s["offset"]:s["offset"] + len(s["data"])] = s["data"]

    open(args.out, "wb").write(bytes(out))
    print("built %s  arch=%s entry=0x%x sections=%d size=%d"
          % (args.out, args.arch, args.entry, len(sections), total))
    for s in sections:
        print("  %-8s off=0x%-6x size=%-6d load=0x%x type=%s"
              % (s["name"], s["offset"], len(s["data"]), s["load"], STYPE_NAME[s["type"]]))


def read_header(path):
    f = open(path, "rb")
    raw = f.read(HDR_SIZE)
    magic, ver, arch, entry, n, flags, table_off, total, _ = HEADER.unpack(raw[:HEADER.size])
    if magic != MAGIC:
        sys.exit("not a dng file: %s" % path)
    f.seek(table_off)
    table = f.read(n * SECTION.size)
    secs = []
    for i in range(n):
        name, off, size, load, typ = SECTION.unpack(table[i * SECTION.size:(i + 1) * SECTION.size])
        secs.append({"name": name.rstrip(b"\x00").decode(errors="replace"),
                     "offset": off, "size": size, "load": load, "type": STYPE_NAME.get(typ, typ)})
    return {"magic": magic.decode(), "version": ver, "arch": ARCH_NAME.get(arch, arch),
            "entry": entry, "flags": flags, "table_off": table_off, "total": total,
            "sections": secs}, f


def info(args):
    h, _ = read_header(args.dng)
    print(json.dumps(h, indent=2, ensure_ascii=False))


def unpack(args):
    h, f = read_header(args.dng)
    for s in h["sections"]:
        if args.name and s["name"] != args.name:
            continue
        f.seek(s["offset"])
        data = f.read(s["size"])
        name = args.out or s["name"] + ".bin"
        open(name, "wb").write(data)
        print("unpacked %-8s %6d bytes -> %s" % (s["name"], len(data), name))


def main():
    ap = argparse.ArgumentParser(description="DONOS dng 镜像工具")
    sub = ap.add_subparsers(dest="cmd", required=True)

    b = sub.add_parser("build")
    b.add_argument("--arch", choices=list(ARCH), required=True)
    b.add_argument("--kernel", required=True)
    b.add_argument("--out", required=True)
    b.add_argument("--entry", type=lambda x: int(x, 0), default=0x7E00)
    b.add_argument("--load", type=lambda x: int(x, 0), default=0x7E00)
    b.add_argument("--resource", action="append")
    b.add_argument("--bootable", action="store_true")
    b.add_argument("--kernel-align", type=int, default=SECT_ALIGN)
    b.set_defaults(func=build)

    i = sub.add_parser("info")
    i.add_argument("dng")
    i.set_defaults(func=info)

    u = sub.add_parser("unpack")
    u.add_argument("dng")
    u.add_argument("--name")
    u.add_argument("--out")
    u.set_defaults(func=unpack)

    args = ap.parse_args()
    args.func(args)


if __name__ == "__main__":
    main()
