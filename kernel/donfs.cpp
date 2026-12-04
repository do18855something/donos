// DONFS —— DONOS 文件系统 (块大小 4 KiB, 32-bit 块号 -> 最大 16 TiB, 面向 1 TB)
//
// 磁盘布局 (分区内):
//   块 0             超级块
//   块 1..bm_end     块位图 (每字节 8 块)
//   块 inode_start   inode 表 (每块 32 个 128 B inode)
//   块 data_start    数据块
//
// inode: mode(u32) size(u32) blocks[12](u32) indirect(u32) links(u32) pad
// 目录: 数据块里放 DirEntry { name[64], inode u32, type u32 }
#include "donos.h"

namespace donfs {

static const uint32_t BLOCK = 4096;
static const uint32_t INODES_PER_BLOCK = 32;
static const uint32_t INODE_SIZE = 128;
static const uint32_t DIRENT_SIZE = 72;
static const uint32_t MAX_DIRENTS = BLOCK / DIRENT_SIZE;

struct SuperBlock {
    char     magic[8];        // "DONFS1\0\0"
    uint32_t version;
    uint32_t block_size;
    uint64_t total_blocks;
    uint32_t root_inode;
    uint32_t inode_count;
    uint32_t bitmap_start;
    uint32_t bitmap_blocks;
    uint32_t inode_start;
    uint32_t inode_blocks;
    uint32_t data_start;
    char     label[32];
    uint8_t  pad[BLOCK - 8 - 4 * 8 - 8 - 32];
};

struct Inode {
    uint32_t mode;            // 0 空, 1 文件, 2 目录
    uint32_t size;
    uint32_t blocks[12];
    uint32_t indirect;
    uint32_t links;
    uint8_t  pad[INODE_SIZE - 4 - 4 - 48 - 4 - 4];
};

struct DirEntry {
    char     name[64];
    uint32_t inode;
    uint32_t type;
};

static int      g_mounted = 0;
static uint64_t g_part_lba = 0;
static uint64_t g_part_sectors = 0;
static SuperBlock g_sb;
static uint8_t  g_block[BLOCK];
static uint8_t  g_block2[BLOCK];

static inline uint64_t block_lba(uint32_t blk) {
    return g_part_lba + (uint64_t)blk * (BLOCK / 512);
}

static bool read_block(uint32_t blk, void *out) {
    if (!ata::read(block_lba(blk), BLOCK / 512, out)) return false;
    return true;
}

static bool write_block(uint32_t blk, const void *in) {
    return ata::write(block_lba(blk), BLOCK / 512, in);
}

static bool read_inode(uint32_t ino, Inode *out) {
    if (ino == 0 || ino >= g_sb.inode_count) return false;
    uint32_t blk = g_sb.inode_start + ino / INODES_PER_BLOCK;
    if (!read_block(blk, g_block)) return false;
    memcpy(out, g_block + (ino % INODES_PER_BLOCK) * INODE_SIZE, INODE_SIZE);
    return true;
}

static bool write_inode(uint32_t ino, const Inode *in) {
    uint32_t blk = g_sb.inode_start + ino / INODES_PER_BLOCK;
    if (!read_block(blk, g_block)) return false;
    memcpy(g_block + (ino % INODES_PER_BLOCK) * INODE_SIZE, in, INODE_SIZE);
    return write_block(blk, g_block);
}

// ---- 位图 ----
static bool bitmap_get(uint32_t blk) {
    uint32_t byte = blk / 8, bit = blk % 8;
    if (!read_block(g_sb.bitmap_start + byte / BLOCK, g_block)) return true;
    return (g_block[byte % BLOCK] >> bit) & 1;
}

static bool bitmap_set(uint32_t blk, int used) {
    uint32_t byte = blk / 8, bit = blk % 8;
    if (!read_block(g_sb.bitmap_start + byte / BLOCK, g_block)) return false;
    if (used) g_block[byte % BLOCK] |= (uint8_t)(1 << bit);
    else      g_block[byte % BLOCK] &= (uint8_t)~(1 << bit);
    return write_block(g_sb.bitmap_start + byte / BLOCK, g_block);
}

static uint32_t alloc_block() {
    for (uint32_t b = g_sb.data_start; b < (uint32_t)g_sb.total_blocks; b++) {
        if (!bitmap_get(b)) { bitmap_set(b, 1); return b; }
    }
    return 0;
}

static uint32_t alloc_inode() {
    for (uint32_t i = 1; i < g_sb.inode_count; i++) {
        Inode in;
        if (!read_inode(i, &in)) return 0;
        if (in.mode == 0) return i;
    }
    return 0;
}

bool mounted() { return g_mounted; }
uint64_t part_lba() { return g_part_lba; }
uint64_t part_sectors() { return g_part_sectors; }
const char *label() { return g_mounted ? g_sb.label : ""; }
uint32_t total_blocks() { return g_mounted ? (uint32_t)g_sb.total_blocks : 0; }
uint32_t free_blocks() {
    if (!g_mounted) return 0;
    // 大分区遍历位图要读几百万次盘, 这里用块总数减元数据区的近似值
    if (g_sb.total_blocks <= g_sb.data_start) return 0;
    return (uint32_t)(g_sb.total_blocks - g_sb.data_start);
}

bool mount_at(uint64_t part_lba_, uint64_t part_sectors_, uint32_t super_off) {
    g_mounted = 0;
    g_part_lba = part_lba_;
    g_part_sectors = part_sectors_;
    if (!read_block(super_off, &g_sb)) return false;
    if (kstrncmp(g_sb.magic, "DONFS1", 6) != 0) return false;
    if (g_sb.block_size != BLOCK) return false;
    g_mounted = 1;
    return true;
}

bool mount(uint64_t part_lba_, uint64_t part_sectors_) {
    return mount_at(part_lba_, part_sectors_, 0);
}

bool format(uint64_t part_lba_, uint64_t part_sectors_, const char *label_) {
    g_mounted = 0;
    g_part_lba = part_lba_;
    g_part_sectors = part_sectors_;

    uint64_t total = part_sectors_ * 512 / BLOCK;
    if (total < 64) return false;
    if (total > 0xFFFFFFFFULL) total = 0xFFFFFFFFULL;   // 16 TiB 上限

    memset(&g_sb, 0, sizeof(g_sb));
    memcpy(g_sb.magic, "DONFS1", 6);
    g_sb.version = 1;
    g_sb.block_size = BLOCK;
    g_sb.total_blocks = total;
    g_sb.root_inode = 1;
    g_sb.inode_count = (uint32_t)(total / 16);
    if (g_sb.inode_count < 64) g_sb.inode_count = 64;
    if (g_sb.inode_count > 1u << 20) g_sb.inode_count = 1u << 20;

    g_sb.bitmap_start = 1;
    g_sb.bitmap_blocks = (uint32_t)((total / 8 + BLOCK - 1) / BLOCK);
    g_sb.inode_start = g_sb.bitmap_start + g_sb.bitmap_blocks;
    g_sb.inode_blocks = (g_sb.inode_count + INODES_PER_BLOCK - 1) / INODES_PER_BLOCK;
    g_sb.data_start = g_sb.inode_start + g_sb.inode_blocks;
    kstrncpy(g_sb.label, label_ ? label_ : "DONFS", sizeof(g_sb.label) - 1);

    // 超级块
    if (!write_block(0, &g_sb)) return false;

    // 位图: 全部清零, 再标记元数据块
    memset(g_block, 0, BLOCK);
    for (uint32_t b = 0; b < g_sb.data_start; b++) {
        uint32_t byte = b / 8;
        // 逐块写位图页
        (void)byte;
    }
    uint32_t bm_write = g_sb.bitmap_blocks;
    if (bm_write > 32) bm_write = 32;
    for (uint32_t blk = 0; blk < bm_write; blk++) {
        memset(g_block, 0, BLOCK);
        for (uint32_t i = 0; i < BLOCK * 8; i++) {
            uint32_t b = blk * BLOCK * 8 + i;
            if (b >= total) break;
            if (b < g_sb.data_start) g_block[i / 8] |= (uint8_t)(1 << (i % 8));
        }
        if (!write_block(g_sb.bitmap_start + blk, g_block)) return false;
    }

    // inode 表: 清空, 根目录 inode 1
    memset(g_block, 0, BLOCK);
    uint32_t clear_inode_blocks = g_sb.inode_blocks;
    if (clear_inode_blocks > 32) clear_inode_blocks = 32;   // 懒格式化: 前 1024 个 inode
    for (uint32_t b = 0; b < clear_inode_blocks; b++)
        if (!write_block(g_sb.inode_start + b, g_block)) return false;

    Inode root;
    memset(&root, 0, sizeof(root));
    root.mode = 2;                       // 目录
    root.links = 1;
    uint32_t rblk = alloc_block();
    if (!rblk) return false;
    root.blocks[0] = rblk;
    if (!write_inode(1, &root)) return false;

    g_mounted = 1;
    return true;
}

// ---- 目录操作 ----
static int dir_find(const char *name, uint32_t *ino_out) {
    Inode root;
    if (!read_inode(g_sb.root_inode, &root)) return -1;
    for (int b = 0; b < 12; b++) {
        if (!root.blocks[b]) continue;
        if (!read_block(root.blocks[b], g_block)) continue;
        for (uint32_t i = 0; i < MAX_DIRENTS; i++) {
            DirEntry *e = (DirEntry *)(g_block + i * DIRENT_SIZE);
            if (!e->name[0]) continue;
            if (kstrcmp(e->name, name) == 0) {
                if (ino_out) *ino_out = e->inode;
                return 0;
            }
        }
    }
    return -1;
}

static int dir_add(const char *name, uint32_t ino, uint32_t type) {
    Inode root;
    if (!read_inode(g_sb.root_inode, &root)) return -1;
    if (!root.blocks[0]) {
        uint32_t b = alloc_block();
        if (!b) return -1;
        root.blocks[0] = b;
        memset(g_block, 0, BLOCK);
        write_block(b, g_block);
    }
    if (!read_block(root.blocks[0], g_block)) return -1;
    for (uint32_t i = 0; i < MAX_DIRENTS; i++) {
        DirEntry *e = (DirEntry *)(g_block + i * DIRENT_SIZE);
        if (!e->name[0]) {
            kstrncpy(e->name, name, sizeof(e->name) - 1);
            e->inode = ino;
            e->type = type;
            return write_block(root.blocks[0], g_block) ? 0 : -1;
        }
    }
    return -1;
}

static int dir_remove(const char *name) {
    Inode root;
    if (!read_inode(g_sb.root_inode, &root)) return -1;
    if (!root.blocks[0]) return -1;
    if (!read_block(root.blocks[0], g_block)) return -1;
    for (uint32_t i = 0; i < MAX_DIRENTS; i++) {
        DirEntry *e = (DirEntry *)(g_block + i * DIRENT_SIZE);
        if (e->name[0] && kstrcmp(e->name, name) == 0) {
            memset(e, 0, DIRENT_SIZE);
            return write_block(root.blocks[0], g_block) ? 0 : -1;
        }
    }
    return -1;
}

int list(char names[][32], int max) {
    if (!g_mounted) return 0;
    Inode root;
    if (!read_inode(g_sb.root_inode, &root)) return 0;
    int n = 0;
    for (int b = 0; b < 12 && n < max; b++) {
        if (!root.blocks[b]) continue;
        if (!read_block(root.blocks[b], g_block)) continue;
        for (uint32_t i = 0; i < MAX_DIRENTS && n < max; i++) {
            DirEntry *e = (DirEntry *)(g_block + i * DIRENT_SIZE);
            if (e->name[0]) kstrncpy(names[n++], e->name, 31);
        }
    }
    return n;
}

int size(const char *name) {
    uint32_t ino;
    if (!g_mounted || dir_find(name, &ino) < 0) return -1;
    Inode in;
    if (!read_inode(ino, &in)) return -1;
    return (int)in.size;
}

int read(const char *name, char *out, int max) {
    uint32_t ino;
    if (!g_mounted || dir_find(name, &ino) < 0) return -1;
    Inode in;
    if (!read_inode(ino, &in)) return -1;
    int n = 0;
    for (int b = 0; b < 12 && n < max - 1; b++) {
        if (!in.blocks[b]) break;
        if (!read_block(in.blocks[b], g_block)) break;
        for (uint32_t i = 0; i < BLOCK && n < max - 1; i++) out[n++] = (char)g_block[i];
    }
    out[n] = 0;
    return n;
}

int write(const char *name, const char *data) {
    return write_len(name, (const uint8_t *)data, (uint32_t)kstrlen(data));
}

int write_len(const char *name, const uint8_t *data, uint32_t len) {
    if (!g_mounted) return -1;
    uint32_t ino;
    int exists = dir_find(name, &ino) == 0;
    Inode in;
    if (exists) {
        if (!read_inode(ino, &in)) return -1;
    } else {
        ino = alloc_inode();
        if (!ino) return -1;
        memset(&in, 0, sizeof(in));
        in.mode = 1;
        in.links = 1;
    }
    uint32_t need = (len + BLOCK - 1) / BLOCK;
    if (need > 12) need = 12;            // 48 KiB, 够用
    for (uint32_t b = 0; b < need; b++) {
        if (!in.blocks[b]) {
            uint32_t nb = alloc_block();
            if (!nb) break;
            in.blocks[b] = nb;
        }
        memset(g_block, 0, BLOCK);
        for (uint32_t i = 0; i < BLOCK && b * BLOCK + i < len; i++)
            g_block[i] = (uint8_t)data[b * BLOCK + i];
        if (!write_block(in.blocks[b], g_block)) return -1;
    }
    in.size = len;
    if (!write_inode(ino, &in)) return -1;
    if (!exists) dir_add(name, ino, 1);
    return 0;
}

int remove(const char *name) {
    uint32_t ino;
    if (!g_mounted || dir_find(name, &ino) < 0) return -1;
    Inode in;
    if (!read_inode(ino, &in)) return -1;
    for (int b = 0; b < 12; b++)
        if (in.blocks[b]) bitmap_set(in.blocks[b], 0);
    in.mode = 0;
    in.size = 0;
    for (int b = 0; b < 12; b++) in.blocks[b] = 0;
    write_inode(ino, &in);
    return dir_remove(name);
}

int clear_all() {
    char names[64][32];
    int n = list(names, 64);
    int c = 0;
    for (int i = 0; i < n; i++) if (remove(names[i]) == 0) c++;
    return c;
}

int file_blocks_impl(const char *name, uint32_t *out, int max) {
    uint32_t ino;
    if (!g_mounted || dir_find(name, &ino) < 0) return -1;
    Inode in;
    if (!read_inode(ino, &in)) return -1;
    int n = 0;
    uint32_t nb = (in.size + BLOCK - 1) / BLOCK;
    for (uint32_t b = 0; b < nb && n < max; b++)
        out[n++] = (b < 12) ? in.blocks[b] : 0;
    return n;
}

} // namespace donfs



namespace fs {
int file_blocks(const char *name, uint32_t *out, int max) {
    return donfs::file_blocks_impl(name, out, max);
}
} // namespace fs
