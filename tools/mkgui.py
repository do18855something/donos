#!/usr/bin/env python3
"""生成带导入表的 PE32+ 图形示例 gui.exe: 调用 MessageBoxA 弹出对话框。"""
import struct, sys

IMAGE_BASE = 0x400000
TEXT_RVA = 0x1000
DATA_RVA = 0x1200
FILE_ALIGN = 0x200
SECT_ALIGN = 0x1000

TEXT = b"Hello from a 64-bit Windows PE !"
CAPTION = b"DONOS Win32"

# 代码骨架 (26 字节)
code = bytearray()
code += b"\x48\x83\xEC\x28"          # sub rsp, 0x28
code += b"\x31\xC9"                  # xor ecx, ecx
code += b"\x48\x8D\x15\x00\x00\x00\x00"   # lea rdx, [rip+text]
code += b"\x4C\x8D\x05\x00\x00\x00\x00"   # lea r8, [rip+caption]
code += b"\x45\x31\xC9"              # xor r9d, r9d
code += b"\xFF\x15\x00\x00\x00\x00"  # call [rip+iat]
code += b"\x48\x83\xC4\x28"          # add rsp, 0x28
code += b"\xC3"                      # ret

# .text 内布局: code(26) + text + caption
text_off = len(code)
cap_off = text_off + len(TEXT) + 1
text_addr = IMAGE_BASE + TEXT_RVA + text_off
cap_addr = IMAGE_BASE + TEXT_RVA + cap_off

# .idata 布局
#   desc(20) + sentinel(20) + IAT(8) + INT(8) + dll + hintname
desc_off = 0
sent_off = 20
iat_off = 40
int_off = 48
dll_off = 56
hint_off = dll_off + len(b"USER32.dll\x00")
iat_rva = DATA_RVA + iat_off
int_rva = DATA_RVA + int_off
dll_rva = DATA_RVA + dll_off
hint_rva = DATA_RVA + hint_off

# 回填 lea/call 的 RIP 相对偏移
# lea rdx 的下一条指令地址 = TEXT_RVA + 6 + 4 = +10? 按序: sub(4) xor(2) = 6, lea 7 字节 -> next = 13
next1 = TEXT_RVA + 13
struct.pack_into("<i", code, 7, text_addr - (IMAGE_BASE + next1))
next2 = TEXT_RVA + 13 + 7
struct.pack_into("<i", code, 14, cap_addr - (IMAGE_BASE + next2))
next3 = TEXT_RVA + 13 + 7 + 3
struct.pack_into("<i", code, 21, (IMAGE_BASE + iat_rva) - (IMAGE_BASE + next3))

text_data = bytes(code) + TEXT + b"\x00" + CAPTION + b"\x00"
idata = bytearray(128)
# IMAGE_IMPORT_DESCRIPTOR
struct.pack_into("<IIIII", idata, 0, int_rva, 0, 0, dll_rva, iat_rva)
# IAT / INT 第一项指向 hint/name
struct.pack_into("<Q", idata, iat_off, hint_rva)
struct.pack_into("<Q", idata, int_off, hint_rva)
idata[dll_off:dll_off + 11] = b"USER32.dll\x00"
struct.pack_into("<H", idata, hint_off, 0)   # hint
idata[hint_off + 2:hint_off + 2 + len(b"MessageBoxA\x00")] = b"MessageBoxA\x00"

raw_text = ((len(text_data) + FILE_ALIGN - 1) // FILE_ALIGN) * FILE_ALIGN
raw_idata = ((len(idata) + FILE_ALIGN - 1) // FILE_ALIGN) * FILE_ALIGN
image_size = SECT_ALIGN + raw_text + raw_idata

dos = bytearray(0x80)
dos[0:2] = b"MZ"
struct.pack_into("<I", dos, 0x3C, 0x80)

coff = struct.pack("<HHIIIHH", 0x8664, 2, 0, 0, 0, 0xF0, 0x0022)

dd = bytearray(16 * 8)
struct.pack_into("<II", dd, 1 * 8, DATA_RVA + desc_off, 40)   # Import Directory

opt = struct.pack("<HBBIIIII QIIHHHHHHIIIIHHQQQQII",
                  0x20B, 1, 0, 0, 0, 0,
                  TEXT_RVA, TEXT_RVA, IMAGE_BASE,
                  SECT_ALIGN, FILE_ALIGN, 4, 0, 0, 0, 4, 0, 0,
                  image_size, 0x200, 0, 3, 0,
                  0x100000, 0x1000, 0x100000, 0x1000, 0, 16) + bytes(dd)

sec1 = struct.pack("<8sIIIIIIHHI", b".text\x00\x00\x00", len(text_data), TEXT_RVA,
                   len(text_data), 0x200, 0, 0, 0, 0, 0x60000020)
sec2 = struct.pack("<8sIIIIIIHHI", b".idata\x00\x00", len(idata), DATA_RVA,
                   len(idata), 0x200 + raw_text, 0, 0, 0, 0, 0xC0000040)

out = bytearray()
out += dos + b"PE\x00\x00" + coff + opt + sec1 + sec2
assert len(out) <= 0x200, len(out)
out += b"\x00" * (0x200 - len(out))
out += text_data + b"\x00" * (raw_text - len(text_data))
out += idata + b"\x00" * (raw_idata - len(idata))
return_ = bytes(out)
open(sys.argv[1] if len(sys.argv) > 1 else "gui.exe", "wb").write(return_)
print("wrote gui.exe (%d bytes, PE32+ with import table)" % len(return_))
