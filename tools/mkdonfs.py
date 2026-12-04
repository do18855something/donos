#!/usr/bin/env python3
"""在 system 分区里生成 DONFS 文件系统 (内核占前 16 块, superblock 从块 16 开始)"""
import struct, sys

BLOCK = 4096
SUPER_OFF = 16          # 内核占块 0..15
MAGIC = b"DONFS1\x00\x00"


def build_donfs(part_blocks, files):
    """part_blocks: 分区总块数; files: [(name, data)]"""
    total = part_blocks - SUPER_OFF
    bitmap_blocks = (total + BLOCK * 8 - 1) // (BLOCK * 8)
    inode_blocks = (64 + BLOCK // 128 - 1) // (BLOCK // 128)
    data_start = SUPER_OFF + 1 + bitmap_blocks + inode_blocks + 1
    img = bytearray(part_blocks * BLOCK)

    sb = bytearray(BLOCK)
    sb[0:8] = MAGIC
    struct.pack_into("<I", sb, 8, 1)            # version
    struct.pack_into("<I", sb, 12, BLOCK)       # block_size
    struct.pack_into("<Q", sb, 16, total)       # total_blocks
    struct.pack_into("<I", sb, 24, 1)           # root_inode
    struct.pack_into("<I", sb, 28, 64)          # inode_count
    struct.pack_into("<I", sb, 32, SUPER_OFF + 1)  # bitmap_start (绝对块号)
    struct.pack_into("<I", sb, 36, bitmap_blocks)
    struct.pack_into("<I", sb, 40, SUPER_OFF + 1 + bitmap_blocks)  # inode_start
    struct.pack_into("<I", sb, 44, inode_blocks)
    struct.pack_into("<I", sb, 48, data_start)
    sb[52:52+8] = b"DONOSYST"
    img[SUPER_OFF * BLOCK:(SUPER_OFF + 1) * BLOCK] = sb

    # inode 表: inode 1 = 根目录
    inode_start = SUPER_OFF + 1 + bitmap_blocks
    root_dir_block = data_start
    inodes = bytearray(inode_blocks * BLOCK)
    # inode 1 (offset 128)
    struct.pack_into("<H", inodes, 128 + 0, 0x41ED)      # mode: dir
    struct.pack_into("<I", inodes, 128 + 4, BLOCK)       # size
    struct.pack_into("<I", inodes, 128 + 24, root_dir_block)  # block[0]
    struct.pack_into("<H", inodes, 128 + 16, 2)          # links
    struct.pack_into("<I", inodes, 128 + 28, 1)          # blocks (512B units)
    img[inode_start * BLOCK:(inode_start + inode_blocks) * BLOCK] = inodes

    # 根目录: . .. + 文件
    dirents = bytearray()
    def add(name, ino, typ):
        n = name.encode()
        rec = struct.pack("<IBBB", ino, 0, len(n), typ) + n
        pad = (4 - len(rec) % 4) % 4
        rec += b"\x00" * pad
        dirents.extend(rec)
    add(".", 1, 2)
    add("..", 1, 2)
    for i, (name, data) in enumerate(files):
        add(name, i + 2, 1)
    img[root_dir_block * BLOCK:root_dir_block * BLOCK + len(dirents)] = dirents

    # 位图: 标记已用块
    bitmap = bytearray(bitmap_blocks * BLOCK)
    used = list(range(0, data_start)) + [root_dir_block]
    for b in used:
        bitmap[b // 8] |= 1 << (b % 8)

    # 文件数据
    next_block = root_dir_block + 1
    for i, (name, data) in enumerate(files):
        nblk = (len(data) + BLOCK - 1) // BLOCK
        ino_off = (i + 2) * 128
        struct.pack_into("<H", inodes, ino_off + 0, 0x81A4)   # mode: file
        struct.pack_into("<I", inodes, ino_off + 4, len(data))
        struct.pack_into("<I", inodes, ino_off + 28, nblk)
        struct.pack_into("<H", inodes, ino_off + 16, 1)       # links
        for b in range(nblk):
            blk = next_block + b
            struct.pack_into("<I", inodes, ino_off + 24 + b * 4, blk)
            img[blk * BLOCK:blk * BLOCK + BLOCK] = data[b*BLOCK:(b+1)*BLOCK].ljust(BLOCK, b"\x00")
            bitmap[blk // 8] |= 1 << (blk % 8)
        next_block += nblk
    img[inode_start * BLOCK:(inode_start + inode_blocks) * BLOCK] = inodes
    img[(SUPER_OFF + 1) * BLOCK:(SUPER_OFF + 1 + bitmap_blocks) * BLOCK] = bitmap
    return bytes(img)


if __name__ == "__main__":
    out = sys.argv[1]
    part_blocks = int(sys.argv[2])
    img = build_donfs(part_blocks, [
        ("motd.txt", b"Welcome to DONOS - system files live in the system partition.\n"),
        ("readme.txt", b"System partition uses DONFS. Kernel is the first 16 blocks.\n"),
    ])
    open(out, "wb").write(img)
    print("donfs: %s (%d blocks)" % (out, part_blocks))
