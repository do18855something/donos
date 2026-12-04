// DONOS ext2/ext4(无 journal & extent) 文件系统: 格式化 + 挂载 + 读写
// 块大小 4 KiB; 支持多块组; 与 Linux mkfs.ext2 兼容的超级块布局。
#include "donos.h"

namespace ext2 {

static const uint32_t BLOCK = 4096;
static const uint32_t INODE_SIZE = 128;
static const uint32_t INODES_PER_BLOCK = BLOCK / INODE_SIZE;   // 32
static const uint32_t BLOCKS_PER_GROUP = 8 * BLOCK;            // 32768 块 = 128 MiB
static const uint32_t INODES_PER_GROUP = 8192;

struct SuperBlock {
    uint32_t s_inodes_count;
    uint32_t s_blocks_count;
    uint32_t s_r_blocks_count;
    uint32_t s_free_blocks_count;
    uint32_t s_free_inodes_count;
    uint32_t s_first_data_block;
    uint32_t s_log_block_size;
    uint32_t s_log_frag_size;
    uint32_t s_blocks_per_group;
    uint32_t s_frags_per_group;
    uint32_t s_inodes_per_group;
    uint32_t s_mtime;
    uint32_t s_wtime;
    uint16_t s_mnt_count;
    uint16_t s_max_mnt_count;
    uint16_t s_magic;
    uint16_t s_state;
    uint16_t s_errors;
    uint16_t s_minor_rev_level;
    uint32_t s_lastcheck;
    uint32_t s_checkinterval;
    uint32_t s_creator_os;
    uint32_t s_rev_level;
    uint16_t s_def_resuid;
    uint16_t s_def_resgid;
    uint32_t s_first_ino;
    uint16_t s_inode_size;
    uint16_t s_block_group_nr;
    uint32_t s_feature_compat;
    uint32_t s_feature_incompat;
    uint32_t s_feature_ro_compat;
    uint8_t  s_uuid[16];
    char     s_volume_name[16];
    char     s_last_mounted[64];
    uint32_t s_algorithm_usage_bitmap;
    uint8_t  s_prealloc_blocks;
    uint8_t  s_prealloc_dir_blocks;
    uint16_t s_padding1;
    uint8_t  s_reserved[760];
} __attribute__((packed));

struct GroupDesc {
    uint32_t bg_block_bitmap;
    uint32_t bg_inode_bitmap;
    uint32_t bg_inode_table;
    uint16_t bg_free_blocks_count;
    uint16_t bg_free_inodes_count;
    uint16_t bg_used_dirs_count;
    uint16_t bg_pad;
    uint8_t  bg_reserved[12];
} __attribute__((packed));

struct Inode {
    uint16_t i_mode;
    uint16_t i_uid;
    uint32_t i_size;
    uint32_t i_atime;
    uint32_t i_ctime;
    uint32_t i_mtime;
    uint32_t i_dtime;
    uint16_t i_gid;
    uint16_t i_links_count;
    uint32_t i_blocks;
    uint32_t i_flags;
    uint32_t i_osd1;
    uint32_t i_block[15];
    uint32_t i_generation;
    uint32_t i_file_acl;
    uint32_t i_dir_acl;
    uint32_t i_faddr;
    uint8_t  i_osd2[12];
} __attribute__((packed));

struct DirEntry {
    uint32_t inode;
    uint16_t rec_len;
    uint8_t  name_len;
    uint8_t  file_type;
    char     name[1];
} __attribute__((packed));

static int      g_mounted = 0;
static uint64_t g_part_lba = 0;
static uint64_t g_part_sectors = 0;
static SuperBlock g_sb;
static uint32_t g_groups = 0;
static uint8_t  g_buf[BLOCK];
static uint8_t  g_buf2[BLOCK];
static GroupDesc g_gd_cache;
static uint32_t g_gd_cache_idx = 0xFFFFFFFF;

static inline uint64_t block_lba(uint32_t blk) { return g_part_lba + (uint64_t)blk * (BLOCK / 512); }

static bool rd(uint32_t blk, void *out) { return ata::read(block_lba(blk), BLOCK / 512, out); }
static bool wr(uint32_t blk, const void *in) { return ata::write(block_lba(blk), BLOCK / 512, in); }

static uint32_t blocks_per_group(uint32_t g) {
    uint32_t first = 1;
    uint32_t total = g_sb.s_blocks_count;
    if (g == g_groups - 1) {
        uint32_t used = first + g * g_sb.s_blocks_per_group;
        return total - used;
    }
    return g_sb.s_blocks_per_group;
}

static bool read_gd(uint32_t g, GroupDesc *out) {
    if (g >= g_groups) return false;
    if (g_gd_cache_idx == g) { *out = g_gd_cache; return true; }
    uint32_t gd_block = 2 + (g * sizeof(GroupDesc)) / BLOCK;
    uint32_t off = (g * sizeof(GroupDesc)) % BLOCK;
    if (!rd(gd_block, g_buf)) return false;
    memcpy(out, g_buf + off, sizeof(GroupDesc));
    g_gd_cache = *out;
    g_gd_cache_idx = g;
    return true;
}

static bool write_gd(uint32_t g, const GroupDesc *gd) {
    uint32_t gd_block = 2 + (g * sizeof(GroupDesc)) / BLOCK;
    uint32_t off = (g * sizeof(GroupDesc)) % BLOCK;
    if (!rd(gd_block, g_buf)) return false;
    memcpy(g_buf + off, gd, sizeof(GroupDesc));
    if (!wr(gd_block, g_buf)) return false;
    g_gd_cache_idx = 0xFFFFFFFF;
    return true;
}

static uint32_t inode_group(uint32_t ino) { return (ino - 1) / g_sb.s_inodes_per_group; }
static uint32_t inode_index(uint32_t ino) { return (ino - 1) % g_sb.s_inodes_per_group; }

static bool read_inode(uint32_t ino, Inode *out) {
    if (ino == 0 || ino > g_sb.s_inodes_count) return false;
    uint32_t g = inode_group(ino), idx = inode_index(ino);
    GroupDesc gd;
    if (!read_gd(g, &gd)) return false;
    uint32_t blk = gd.bg_inode_table + (idx * INODE_SIZE) / BLOCK;
    uint32_t off = (idx * INODE_SIZE) % BLOCK;
    if (!rd(blk, g_buf)) return false;
    memcpy(out, g_buf + off, sizeof(Inode));
    return true;
}

static bool write_inode(uint32_t ino, const Inode *in) {
    uint32_t g = inode_group(ino), idx = inode_index(ino);
    GroupDesc gd;
    if (!read_gd(g, &gd)) return false;
    uint32_t blk = gd.bg_inode_table + (idx * INODE_SIZE) / BLOCK;
    uint32_t off = (idx * INODE_SIZE) % BLOCK;
    if (!rd(blk, g_buf)) return false;
    memcpy(g_buf + off, in, sizeof(Inode));
    return wr(blk, g_buf);
}

// ---- 位图 ----
static bool bitmap_alloc(uint32_t g, uint32_t start, uint32_t count, uint32_t *out) {
    GroupDesc gd;
    if (!read_gd(g, &gd)) return false;
    for (uint32_t b = 0; b < (BLOCK * 8); b++) {
        uint32_t blk = start + b / (BLOCK * 8);
        uint32_t bit = b % (BLOCK * 8);
        if (blk >= g_sb.s_blocks_count) break;
        if (!rd(gd.bg_block_bitmap + b / (BLOCK * 8), g_buf)) return false;
        if (g_buf[(bit) / 8] & (1 << (bit % 8))) continue;
        g_buf[bit / 8] |= (uint8_t)(1 << (bit % 8));
        if (!wr(gd.bg_block_bitmap + b / (BLOCK * 8), g_buf)) return false;
        *out = blk;
        return true;
    }
    (void)count;
    return false;
}

static uint32_t alloc_block() {
    // 简化: 从第 0 组数据区开始找空块
    for (uint32_t g = 0; g < g_groups; g++) {
        GroupDesc gd;
        if (!read_gd(g, &gd)) return 0;
        if (gd.bg_free_blocks_count == 0) continue;
        uint32_t base = (g == 0) ? 1 + g_sb.s_blocks_per_group * 0 : 1;
        (void)base;
        uint32_t idx = 0;
        if (!bitmap_alloc(g, 0, 0, &idx)) continue;
        return idx;
    }
    return 0;
}

// ---- 挂载 ----
bool mounted() { return g_mounted; }
const char *label() { return g_mounted ? g_sb.s_volume_name : ""; }
uint32_t total_blocks() { return g_mounted ? g_sb.s_blocks_count : 0; }
uint32_t free_blocks() { return g_mounted ? g_sb.s_free_blocks_count : 0; }

bool mount(uint64_t part_lba_, uint64_t part_sectors_) {
    g_mounted = 0;
    g_part_lba = part_lba_;
    g_part_sectors = part_sectors_;
    // 超级块在分区内偏移 1024
    if (!ata::read(part_lba_ + 2, 2, g_buf)) return false;   // 1024..2047
    memcpy(&g_sb, g_buf, sizeof(g_sb));
    if (g_sb.s_magic != 0xEF53) return false;
    if (g_sb.s_log_block_size != 2) return false;             // 4 KiB
    g_groups = (g_sb.s_blocks_count - g_sb.s_first_data_block + g_sb.s_blocks_per_group - 1) / g_sb.s_blocks_per_group;
    if (!g_groups) return false;
    g_gd_cache_idx = 0xFFFFFFFF;
    g_mounted = 1;
    return true;
}

// ---- 格式化 ----
bool format(uint64_t part_lba_, uint64_t part_sectors_, const char *label_, int ext4) {
    g_mounted = 0;
    g_part_lba = part_lba_;
    g_part_sectors = part_sectors_;

    uint32_t total = (uint32_t)(part_sectors_ * 512 / BLOCK);
    if (total < 128) return false;
    // 上限 2 TiB (32 位块号 * 4KiB 的 ext2 限制为 16TiB, 这里按 1TB 需求)
    if (total > (uint32_t)(1u << 29)) total = 1u << 29;

    uint32_t groups = (total - 1 + BLOCKS_PER_GROUP - 1) / BLOCKS_PER_GROUP;
    if (groups == 0) groups = 1;
    uint32_t gd_blocks = (groups * 32 + BLOCK - 1) / BLOCK;
    uint32_t inode_table_blocks = INODES_PER_GROUP / INODES_PER_BLOCK;   // 256 块/组

    memset(&g_sb, 0, sizeof(g_sb));
    g_sb.s_inodes_count = groups * INODES_PER_GROUP;
    g_sb.s_blocks_count = total;
    g_sb.s_r_blocks_count = total / 20;
    g_sb.s_free_blocks_count = total - 1 - gd_blocks - groups * (1 + 1 + inode_table_blocks);
    g_sb.s_free_inodes_count = g_sb.s_inodes_count - 11;   // 保留前 10 个 + 根目录
    g_sb.s_first_data_block = 1;
    g_sb.s_log_block_size = 2;                             // 4096
    g_sb.s_log_frag_size = 2;
    g_sb.s_blocks_per_group = BLOCKS_PER_GROUP;
    g_sb.s_frags_per_group = BLOCKS_PER_GROUP;
    g_sb.s_inodes_per_group = INODES_PER_GROUP;
    g_sb.s_magic = 0xEF53;
    g_sb.s_state = 1;                                       // clean
    g_sb.s_errors = 1;
    g_sb.s_rev_level = 1;
    g_sb.s_first_ino = 11;
    g_sb.s_inode_size = INODE_SIZE;
    g_sb.s_feature_compat = 0;
    g_sb.s_feature_incompat = 0;
    g_sb.s_feature_ro_compat = 0;
    // ext4 标记: 只置 ro_compat 的 sparse_super 位, 保持 ext2 兼容
    if (ext4) g_sb.s_feature_ro_compat = 0x1;
    kstrncpy(g_sb.s_volume_name, label_ ? label_ : (ext4 ? "DONOS-EXT4" : "DONOS-EXT2"), 15);

    // 超级块写两处: 分区内偏移 1024
    memset(g_buf, 0, BLOCK);
    memcpy(g_buf, &g_sb, sizeof(g_sb));
    if (!ata::write(part_lba_ + 2, 8, g_buf)) return false;   // 4096 字节

    // 组描述符表 (块 2 起)
    memset(g_buf, 0, BLOCK);
    uint32_t gd_per_block = BLOCK / sizeof(GroupDesc);
    for (uint32_t g = 0; g < groups; g++) {
        GroupDesc gd;
        memset(&gd, 0, sizeof(gd));
        uint32_t base = 2 + gd_blocks + g * (1 + 1 + inode_table_blocks + 0);
        gd.bg_block_bitmap = base;
        gd.bg_inode_bitmap = base + 1;
        gd.bg_inode_table = base + 2;
        gd.bg_free_blocks_count = (uint16_t)(g_sb.s_blocks_per_group - 1 - 1 - inode_table_blocks);
        gd.bg_free_inodes_count = INODES_PER_GROUP;
        gd.bg_used_dirs_count = 0;
        memcpy(g_buf + (g % gd_per_block) * sizeof(gd), &gd, sizeof(gd));
        if ((g % gd_per_block) == gd_per_block - 1 || g == groups - 1) {
            if (!wr(2 + g / gd_per_block, g_buf)) return false;
            memset(g_buf, 0, BLOCK);
        }
    }

    // 位图: 标记元数据块; 只写第 0 组 (大分区懒格式化)
    {
        uint32_t base = 2 + gd_blocks;
        uint32_t meta_end = 2 + gd_blocks + (1 + 1 + inode_table_blocks);
        memset(g_buf, 0, BLOCK);
        for (uint32_t b = 0; b < BLOCK * 8 && b < meta_end + 64; b++) {
            if (b < meta_end) g_buf[b / 8] |= (uint8_t)(1 << (b % 8));
        }
        if (!wr(base, g_buf)) return false;
        memset(g_buf, 0, BLOCK);
        if (!wr(base + 1, g_buf)) return false;
    }

    // inode 表: 清零前 11 个 inode 所在块, 建根目录 (inode 2)
    {
        uint32_t itab = 2 + gd_blocks + 2;
        memset(g_buf, 0, BLOCK);
        if (!wr(itab, g_buf)) return false;
        if (!wr(itab + 1, g_buf)) return false;

        Inode root;
        memset(&root, 0, sizeof(root));
        root.i_mode = 0x41ED;          // drwxr-xr-x
        root.i_links_count = 2;
        root.i_size = BLOCK;
        root.i_blocks = BLOCK / 512;
        uint32_t dblk = 2 + gd_blocks + 2 + inode_table_blocks;   // 数据区第一块
        root.i_block[0] = dblk;
        memcpy(g_buf + 2 * INODE_SIZE, &root, sizeof(root));
        if (!wr(itab, g_buf)) return false;

        // 根目录: "." 和 ".."
        memset(g_buf2, 0, BLOCK);
        DirEntry *e1 = (DirEntry *)g_buf2;
        e1->inode = 2; e1->rec_len = 12; e1->name_len = 1; e1->file_type = 2; e1->name[0] = '.';
        DirEntry *e2 = (DirEntry *)(g_buf2 + 12);
        e2->inode = 2; e2->rec_len = (uint16_t)(BLOCK - 12); e2->name_len = 2; e2->file_type = 2;
        e2->name[0] = '.'; e2->name[1] = '.';
        if (!wr(dblk, g_buf2)) return false;
    }

    g_mounted = 0;
    return mount(part_lba_, part_sectors_);
}

// ---- 目录/文件 ----
static int dir_lookup(const char *name, uint32_t *ino_out) {
    Inode root;
    if (!read_inode(2, &root)) return -1;
    for (int b = 0; b < 12; b++) {
        if (!root.i_block[b]) break;
        if (!rd(root.i_block[b], g_buf)) return -1;
        uint32_t off = 0;
        while (off < BLOCK) {
            DirEntry *e = (DirEntry *)(g_buf + off);
            if (!e->rec_len) break;
            if (e->inode && e->name_len && kstrncmp(e->name, name, e->name_len) == 0 &&
                kstrlen(name) == e->name_len) {
                if (ino_out) *ino_out = e->inode;
                return 0;
            }
            off += e->rec_len;
        }
    }
    return -1;
}

static int dir_add(const char *name, uint32_t ino, uint8_t type) {
    Inode root;
    if (!read_inode(2, &root)) return -1;
    uint32_t blk = root.i_block[0];
    if (!blk) return -1;
    if (!rd(blk, g_buf)) return -1;
    uint32_t off = 0;
    while (off < BLOCK) {
        DirEntry *e = (DirEntry *)(g_buf + off);
        if (!e->rec_len) break;
        uint32_t need = (uint32_t)(8 + kstrlen(name) + 3) & ~3u;
        uint32_t used = e->inode ? ((8 + e->name_len + 3) & ~3u) : 0;
        if (!e->inode || e->rec_len - used >= need) {
            if (!e->inode) {
                e->inode = ino;
                e->name_len = (uint8_t)kstrlen(name);
                e->file_type = type;
                kstrncpy(e->name, name, e->name_len);
                if (!wr(blk, g_buf)) return -1;
                return 0;
            }
            uint16_t old = e->rec_len;
            e->rec_len = (uint16_t)used;
            DirEntry *n = (DirEntry *)(g_buf + off + used);
            n->inode = ino;
            n->rec_len = (uint16_t)(old - used);
            n->name_len = (uint8_t)kstrlen(name);
            n->file_type = type;
            kstrncpy(n->name, name, n->name_len);
            if (!wr(blk, g_buf)) return -1;
            return 0;
        }
        off += e->rec_len;
    }
    return -1;
}

static int dir_remove(const char *name) {
    Inode root;
    if (!read_inode(2, &root)) return -1;
    uint32_t blk = root.i_block[0];
    if (!blk) return -1;
    if (!rd(blk, g_buf)) return -1;
    uint32_t off = 0;
    while (off < BLOCK) {
        DirEntry *e = (DirEntry *)(g_buf + off);
        if (!e->rec_len) break;
        if (e->inode && e->name_len == kstrlen(name) && kstrncmp(e->name, name, e->name_len) == 0) {
            e->inode = 0;
            e->name_len = 0;
            if (!wr(blk, g_buf)) return -1;
            return 0;
        }
        off += e->rec_len;
    }
    return -1;
}

int list(char names[][32], int max) {
    if (!g_mounted) return 0;
    Inode root;
    if (!read_inode(2, &root)) return 0;
    int n = 0;
    for (int b = 0; b < 12 && n < max; b++) {
        if (!root.i_block[b]) break;
        if (!rd(root.i_block[b], g_buf)) break;
        uint32_t off = 0;
        while (off < BLOCK && n < max) {
            DirEntry *e = (DirEntry *)(g_buf + off);
            if (!e->rec_len) break;
            if (e->inode && e->name_len && !(e->name[0] == '.')) {
                kstrncpy(names[n++], e->name, (int)e->name_len < 31 ? (int)e->name_len : 31);
            }
            off += e->rec_len;
        }
    }
    return n;
}

int size(const char *name) {
    uint32_t ino;
    if (dir_lookup(name, &ino) < 0) return -1;
    Inode in;
    if (!read_inode(ino, &in)) return -1;
    return (int)in.i_size;
}

int read(const char *name, char *out, int max) {
    uint32_t ino;
    if (dir_lookup(name, &ino) < 0) return -1;
    Inode in;
    if (!read_inode(ino, &in)) return -1;
    int n = 0;
    for (int b = 0; b < 12 && n < max - 1; b++) {
        if (!in.i_block[b]) break;
        if (!rd(in.i_block[b], g_buf)) break;
        for (uint32_t i = 0; i < BLOCK && n < max - 1 && (uint32_t)n < in.i_size; i++)
            out[n++] = (char)g_buf[i];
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
    int exists = dir_lookup(name, &ino) == 0;
    Inode in;
    if (exists) {
        if (!read_inode(ino, &in)) return -1;
    } else {
        // 分配 inode 11 之后的第一个空槽 (简化: 线性找)
        ino = 0;
        for (uint32_t i = 11; i < 64; i++) {
            Inode t;
            if (!read_inode(i, &t)) break;
            if (t.i_mode == 0) { ino = i; break; }
        }
        if (!ino) return -1;
        memset(&in, 0, sizeof(in));
        in.i_mode = 0x81A4;      // -rw-r--r--
        in.i_links_count = 1;
    }
    uint32_t need = (len + BLOCK - 1) / BLOCK;
    if (need > 12) need = 12;
    for (uint32_t b = 0; b < need; b++) {
        if (!in.i_block[b]) {
            uint32_t nb = alloc_block();
            if (!nb) break;
            in.i_block[b] = nb;
        }
        memset(g_buf, 0, BLOCK);
        for (uint32_t i = 0; i < BLOCK && b * BLOCK + i < len; i++)
            g_buf[i] = (uint8_t)data[b * BLOCK + i];
        if (!wr(in.i_block[b], g_buf)) return -1;
    }
    in.i_size = len;
    in.i_blocks = need * (BLOCK / 512);
    if (!write_inode(ino, &in)) return -1;
    if (!exists) dir_add(name, ino, 1);
    return 0;
}

int remove(const char *name) {
    uint32_t ino;
    if (dir_lookup(name, &ino) < 0) return -1;
    Inode in;
    if (!read_inode(ino, &in)) return -1;
    in.i_mode = 0;
    in.i_links_count = 0;
    in.i_size = 0;
    write_inode(ino, &in);
    return dir_remove(name);
}

int clear_all() {
    char names[64][32];
    int n = list(names, 64), c = 0;
    for (int i = 0; i < n; i++) if (remove(names[i]) == 0) c++;
    return c;
}

} // namespace ext2
