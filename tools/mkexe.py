#!/usr/bin/env python3
"""生成 64 位 Windows PE32+ 示例程序 hello.exe (DONOS 用)

x86-64 代码在 DONOS 的 64 位内核里可以直接执行(不必切兼容模式):
    mov rdi, 0xB8xxx      ; VGA 文本显存
    mov rsi, msg          ; ImageBase + msg_rva
    mov ecx, len
    rep movsb
    ret
"""
import struct, sys

IMAGE_BASE = 0x400000
SECTION_RVA = 0x1000
FILE_ALIGN = 0x200
SECT_ALIGN = 0x1000
ROW = 2 * 160

MSG = b"DONOS: hello from a 64-bit Windows PE !   "


def build():
    dst = 0x300000          # 普通 RAM, 内核执行后读回验证
    headers_size = 0x200
    raw_size = 0x200
    msg_rva = SECTION_RVA + raw_size

    code = (b"\x48\xBF" + struct.pack("<Q", dst) +
            b"\x48\xBE" + struct.pack("<Q", IMAGE_BASE + msg_rva) +
            b"\xB9" + struct.pack("<I", len(MSG)) +
            b"\xF3\xA4" +
            b"\xC3")

    section_data = code + b"\x00" * (raw_size - len(code)) + MSG
    section_size = ((len(section_data) + FILE_ALIGN - 1) // FILE_ALIGN) * FILE_ALIGN
    section_data += b"\x00" * (section_size - len(section_data))
    image_size = SECT_ALIGN + ((len(section_data) + SECT_ALIGN - 1) // SECT_ALIGN) * SECT_ALIGN

    dos = bytearray(0x80)
    dos[0:2] = b"MZ"
    struct.pack_into("<I", dos, 0x3C, 0x80)

    coff = struct.pack("<HHIIIHH",
                       0x8664,        # x86-64
                       1,
                       0, 0, 0,
                       0x70,          # PE32+ optional header 大小 112 (0x70)
                       0x0022)        # executable | large address aware

    opt = struct.pack("<HBBIIIII QIIHHHHHHIIIIHHQQQQII",
                      0x20B, 1, 0,
                      0, 0, 0,
                      SECTION_RVA,      # entry
                      SECTION_RVA,      # base of code
                      IMAGE_BASE,       # 8 字节
                      SECT_ALIGN, FILE_ALIGN,
                      4, 0, 0, 0,
                      4, 0,
                      0,
                      image_size,
                      headers_size,
                      0,
                      3,                # console
                      0,
                      0x100000, 0x1000, 0x100000, 0x1000,
                      0, 16)

    sec = struct.pack("<8sIIIIIIHHI",
                      b".text\x00\x00\x00",
                      len(section_data), SECTION_RVA, len(section_data),
                      0x200, 0, 0, 0, 0,
                      0x60000020)

    out = bytearray()
    out += dos
    out += b"PE\x00\x00"
    out += coff
    out += opt
    out += sec
    out += b"\x00" * (headers_size - len(out))
    out += section_data
    return bytes(out)


if __name__ == "__main__":
    data = build()
    path = sys.argv[1] if len(sys.argv) > 1 else "hello.exe"
    open(path, "wb").write(data)
    print("wrote %s (%d bytes, PE32+ x86-64)" % (path, len(data)))
