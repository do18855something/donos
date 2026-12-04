// DONOS exFAT 只读支持 (数据分区; 注意 UEFI 规范要求 ESP 必须是 FAT12/16/32)
#include "donos.h"

namespace exfat {

static int      g_mounted = 0;
static uint64_t g_part_lba = 0;
static uint64_t g_part_sectors = 0;
static uint32_t g_fat_lba = 0;          // FAT 起始扇区 (相对分区)
static uint32_t g_heap_lba = 0;         // 簇堆起始扇区
static uint32_t g_cluster_count = 0;
static uint32_t g_root_cluster = 0;
static uint8_t  g_spc = 1;              // 每簇扇区数
static uint8_t  g_sector_shift = 9;
static uint8_t  g_spc_shift = 0;
static char     g_label[12];

static uint8_t g_buf[4096] __attribute__((aligned(512)));

static inline uint64_t clus_lba(uint32_t c) {
    return g_part_lba + g_heap_lba + (uint64_t)(c - 2) * g_spc;
}

static bool rd(uint64_t lba, uint8_t cnt, void *buf) { return ata::read(lba, cnt, buf); }

static uint32_t fat_next(uint32_t c) {
    uint64_t lba = g_part_lba + g_fat_lba + (uint64_t)(c * 4) / 512;
    if (!rd(lba, 1, g_buf)) return 0xFFFFFFFF;
    return *(uint32_t *)(g_buf + (c * 4) % 512);
}

bool mounted() { return g_mounted; }
const char *label() { return g_label; }
uint32_t total_blocks() { return g_cluster_count; }

bool mount(uint64_t part_lba, uint64_t part_sectors) {
    g_mounted = 0;
    g_part_lba = part_lba;
    g_part_sectors = part_sectors;

    if (!rd(part_lba, 1, g_buf)) return false;
    if (kstrncmp((const char *)g_buf + 3, "EXFAT   ", 8) != 0) return false;

    uint8_t *b = g_buf;
    g_fat_lba       = *(uint32_t *)(b + 80);
    g_heap_lba      = *(uint32_t *)(b + 88);
    g_cluster_count = *(uint32_t *)(b + 92);
    g_root_cluster  = *(uint32_t *)(b + 96);
    g_sector_shift  = b[108];
    g_spc_shift     = b[109];
    g_spc           = (uint8_t)(1u << g_spc_shift);
    if (g_sector_shift != 9) return false;       // 只支持 512B 扇区
    if (g_spc == 0 || g_spc > 128) return false;
    if (g_root_cluster < 2) return false;

    for (int i = 0; i < 11; i++) g_label[i] = (char)b[120 + i * 2];
    g_label[11] = 0;

    g_mounted = 1;
    return true;
}

// 遍历根目录, 返回文件数; 同时可用于按名字查找
static int scan_dir(const char *want, char names[][32], int max, int *found_size,
                    uint32_t *found_clus) {
    uint32_t clus = g_root_cluster;
    int n = 0;
    int guard = 0;
    while (clus >= 2 && clus < g_cluster_count + 2 && guard++ < 4096) {
        if (!rd(clus_lba(clus), g_spc, g_buf)) break;
        uint32_t total = (uint32_t)g_spc * 512;
        uint32_t off = 0;
        while (off + 32 <= total) {
            uint8_t *e = g_buf + off;
            uint8_t type = e[0];
            if (type == 0x00) return n;               // 目录结束
            if (type == 0x85) {
                uint8_t secs = e[1];
                uint8_t attr = e[4];
                // 找 stream + name
                uint32_t first = 0, size = 0;
                char name[64]; int nl = 0;
                int ok = 0;
                for (int s = 1; s <= secs && off + s * 32 + 32 <= total; s++) {
                    uint8_t *se = e + s * 32;
                    if (se[0] == 0xC0) {
                        first = *(uint32_t *)(se + 20);
                        size = *(uint32_t *)(se + 24);
                        nl = se[3];
                        ok = 1;
                    } else if (se[0] == 0xC1 && ok) {
                        for (int k = 0; k < 15 && nl < 63; k++) {
                            uint16_t ch = *(uint16_t *)(se + 2 + k * 2);
                            if (!ch) break;
                            name[nl++] = (ch < 128) ? (char)ch : '?';
                        }
                        if (nl >= 63) break;
                    }
                }
                name[nl] = 0;
                if (ok && !(attr & 0x10) && nl > 0) {      // 非目录
                    if (want && kstrcmp(name, want) == 0) {
                        if (found_size) *found_size = (int)size;
                        if (found_clus) *found_clus = first;
                        return 1;
                    } else if (!want && names && n < max) {
                        kstrncpy(names[n], name, 31);
                        n++;
                    }
                }
            }
            off += 32;
        }
        clus = fat_next(clus);
    }
    return want ? -1 : n;
}

int list(char names[][32], int max) {
    if (!g_mounted) return 0;
    return scan_dir(0, names, max, 0, 0);
}

int size(const char *name) {
    if (!g_mounted) return -1;
    int sz = 0;
    if (scan_dir(name, 0, 0, &sz, 0) == 1) return sz;
    return -1;
}

int read(const char *name, char *out, int max) {
    if (!g_mounted) return -1;
    int sz = 0;
    uint32_t clus = 0;
    if (scan_dir(name, 0, 0, &sz, &clus) != 1) return -1;
    int n = 0, guard = 0;
    while (clus >= 2 && n < max - 1 && guard++ < 4096) {
        if (!rd(clus_lba(clus), g_spc, g_buf)) break;
        uint32_t total = (uint32_t)g_spc * 512;
        for (uint32_t i = 0; i < total && n < max - 1 && n < sz; i++) out[n++] = (char)g_buf[i];
        if (n >= sz) break;
        clus = fat_next(clus);
    }
    out[n] = 0;
    return n;
}

} // namespace exfat
