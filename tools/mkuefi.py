#!/usr/bin/env python3
"""生成 UEFI 可引导的 GPT 磁盘镜像: ESP(FAT16) 里放 EFI/BOOT/BOOTX64.EFI"""
import struct, sys, os, subprocess, zlib, tempfile

ESP_TYPE  = bytes.fromhex("28732ac11ff8d211ba4b00a0c93ec93b")   # EFI System Partition
DATA_TYPE = bytes.fromhex("dad0d0d0000040008000000000000001")   # DONOS 数据分区

def guid_bytes(b):
    # 已经是磁盘字节序
    return b

def build(out_path, efi_bin, total_mb=96, esp_mb=64, mbr_bin=None, kernel_bin=None, fat_ver=32, spc=1, gpt_only=False):
    total = total_mb * 1024 * 1024
    img = bytearray(total)

    esp_start = 2048                      # 1 MiB
    esp_sectors = esp_mb * 1024 * 1024 // 512
    esp_end = esp_start + esp_sectors - 1
    sys_start = esp_end + 1
    sys_sectors = 512
    donfs_start = sys_start + sys_sectors
    donfs_end = total // 512 - 34

    # 1) 先做一个 FAT16 子镜像, 塞入 EFI/BOOT/BOOTX64.EFI
    with tempfile.TemporaryDirectory() as td:
        fat = os.path.join(td, "esp.img")
        cmd = ["mkfs.vfat", "-F", str(fat_ver), "-C", "-n", "DONOSESP"]
        if spc:
            cmd += ["-s", str(spc)]
        cmd += [fat, str(esp_sectors // 2)]
        subprocess.run(cmd, check=True,
                       stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
        def mt(cmd):
            r = subprocess.run(cmd, capture_output=True)
            if r.returncode != 0:
                print("  warn:", cmd[0], cmd[-1], r.stderr.decode(errors="ignore").strip()[:70])
            return r.returncode
        mt(["mmd", "-i", fat, "::/EFI"])
        mt(["mmd", "-i", fat, "::/EFI/BOOT"])
        mt(["mcopy", "-i", fat, efi_bin, "::/EFI/BOOT/BOOTX64.EFI"])
        mt(["mcopy", "-i", fat, efi_bin, "::/BOOTX64.EFI"])
        nsh = os.path.join(td, "startup.nsh")
        with open(nsh, "w") as f:
            f.write("@echo -off\r\n")
            f.write("echo Launching DONOS...\r\n")
            for i in range(4):
                f.write("if exist fs%d:\\EFI\\BOOT\\BOOTX64.EFI then\r\n" % i)
                f.write("  fs%d:\\EFI\\BOOT\\BOOTX64.EFI\r\n" % i)
                f.write("endif\r\n")
        mt(["mcopy", "-i", fat, nsh, "::/startup.nsh"])
        # 校验
        chk = subprocess.run(["mdir", "-i", fat, "::/EFI/BOOT"], capture_output=True)
        if b"BOOTX64" not in chk.stdout:
            print("  ERROR: BOOTX64.EFI 未写入 ESP")
        fat_bytes = open(fat, "rb").read()
    img[esp_start * 512: esp_start * 512 + len(fat_bytes)] = fat_bytes

    # 2) 混合 MBR: 引导代码 + 三个真实分区项 (+ 保护项放最后)
    if mbr_bin:
        mb = open(mbr_bin, "rb").read()
        img[0:len(mb)] = mb            # 446 字节引导代码
    def mbr_entry(i, ptype, first, count, active=False):
        e = 446 + i * 16
        img[e] = 0x80 if active else 0x00
        img[e + 1:e + 4] = b"\xFE\xFF\xFF"
        img[e + 4] = ptype
        img[e + 5:e + 8] = b"\xFE\xFF\xFF"
        struct.pack_into("<I", img, e + 8, first)
        struct.pack_into("<I", img, e + 12, count)
    if gpt_only:
        mbr_entry(0, 0xEE, 1, min((total // 512) - 1, 0xFFFFFFFF))
    else:
        mbr_entry(0, 0xEF, esp_start, esp_sectors, active=True)
        if kernel_bin:
            mbr_entry(1, 0xDA, sys_start, sys_sectors)
        if donfs_end > donfs_start:
            mbr_entry(2, 0xDB, donfs_start, donfs_end - donfs_start + 1)
    img[510], img[511] = 0x55, 0xAA

    # 3) GPT 头 + 分区项
    entries = bytearray(128 * 128)
    def put(i, tguid, first, last, name):
        o = i * 128
        entries[o:o+16] = tguid
        entries[o+16:o+32] = tguid
        struct.pack_into("<Q", entries, o + 32, first)
        struct.pack_into("<Q", entries, o + 40, last)
        nm = name.encode("utf-16-le")
        entries[o+56:o+56+len(nm)] = nm

    put(0, ESP_TYPE, esp_start, esp_end, "EFI System")

    # 兼容 Legacy: 额外加 system(0xDA) 与 donfs(0xDB) 两个分区
    if kernel_bin:
        put(1, DATA_TYPE, sys_start, sys_start + sys_sectors - 1, "DONOS system")
        k = open(kernel_bin, "rb").read()
        off = sys_start * 512
        img[off:off + len(k)] = k
    if donfs_end > donfs_start:
        put(2, bytes.fromhex("dbd0d0d0000040008000000000000001"),
            donfs_start, donfs_end, "DONOS data")

    hdr = bytearray(512)
    hdr[0:8] = b"EFI PART"
    struct.pack_into("<I", hdr, 8, 0x10000)        # Revision 1.0
    struct.pack_into("<I", hdr, 12, 92)            # HeaderSize
    struct.pack_into("<Q", hdr, 24, 1)             # MyLBA
    struct.pack_into("<Q", hdr, 32, (total // 512) - 1)   # AlternateLBA
    struct.pack_into("<Q", hdr, 40, 34)            # FirstUsableLBA
    struct.pack_into("<Q", hdr, 48, (total // 512) - 34)  # LastUsableLBA
    # 56..71 DiskGUID (保持全零)
    struct.pack_into("<Q", hdr, 72, 2)             # PartitionEntryLBA
    struct.pack_into("<I", hdr, 80, 128)           # NumberOfPartitionEntries
    struct.pack_into("<I", hdr, 84, 128)           # SizeOfPartitionEntry
    struct.pack_into("<I", hdr, 88, zlib.crc32(bytes(entries)) & 0xFFFFFFFF)
    struct.pack_into("<I", hdr, 16, zlib.crc32(bytes(hdr[:92])) & 0xFFFFFFFF)
    img[512:1024] = bytes(hdr)
    img[1024:1024 + len(entries)] = bytes(entries)

    # 备份 GPT
    last_lba = (total // 512) - 1
    bak_entries_lba = last_lba - 32
    img[bak_entries_lba * 512: bak_entries_lba * 512 + len(entries)] = bytes(entries)
    bak = bytearray(hdr)
    struct.pack_into("<Q", bak, 24, last_lba)
    struct.pack_into("<Q", bak, 32, 1)
    struct.pack_into("<Q", bak, 72, bak_entries_lba)
    struct.pack_into("<I", bak, 16, 0)
    struct.pack_into("<I", bak, 16, zlib.crc32(bytes(bak[:92])) & 0xFFFFFFFF)
    img[last_lba * 512: last_lba * 512 + 512] = bytes(bak)

    open(out_path, "wb").write(bytes(img))
    print("built %s (%.0f MiB, ESP %d MiB @LBA %d)" %
          (out_path, len(img) / 1048576, esp_mb, esp_start))

if __name__ == "__main__":
    out = sys.argv[1] if len(sys.argv) > 1 else "out/donos-uefi.img"
    efi = sys.argv[2] if len(sys.argv) > 2 else "/tmp/BOOTX64.EFI"
    mbr = sys.argv[3] if len(sys.argv) > 3 else None
    kern = sys.argv[4] if len(sys.argv) > 4 else None
    gpt_only = (len(sys.argv) > 5 and sys.argv[5] == "gpt")
    build(out, efi, mbr_bin=mbr, kernel_bin=kern, gpt_only=gpt_only)
