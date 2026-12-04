// DONOS 分区表解析 (MBR / GPT)
#include "donos.h"

namespace part {

static uint8_t g_mbr[512];
static uint8_t g_sect[512];
static int     g_is_gpt = 0;

// DONFS 分区的 GPT 类型 GUID: d0n0f500-0000-4000-8000-0000000000ff
static const uint8_t DONFS_GUID[16] = {
    0x00, 0xf5, 0x0f, 0xd0, 0x00, 0x00, 0x00, 0x40,
    0x80, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0xff
};

static inline uint32_t rd32(const uint8_t *p) {
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}
static inline uint64_t rd64(const uint8_t *p) {
    return (uint64_t)rd32(p) | ((uint64_t)rd32(p + 4) << 32);
}

static void utf16_to_ascii(char *dst, const uint8_t *src, int max) {
    int n = 0;
    for (int i = 0; i < 36 && n < max - 1; i++) {
        uint16_t c = (uint16_t)(src[i * 2] | (src[i * 2 + 1] << 8));
        if (!c) break;
        dst[n++] = (c < 128) ? (char)c : '?';
    }
    dst[n] = 0;
}

static int ext_scan(uint32_t ext_lba, Entry *out, int max, int n);

static int mbr_scan(Entry *out, int max) {
    int n = 0;
    for (int i = 0; i < 4 && n < max; i++) {
        const uint8_t *e = g_mbr + 446 + i * 16;
        uint8_t type = e[4];
        uint32_t lba = rd32(e + 8);
        uint32_t secs = rd32(e + 12);
        if (!type || !secs) continue;
        if (type == 0x05 || type == 0x0F) {   // 扩展分区: 走 EBR 链
            n = ext_scan(lba, out, max, n);
            continue;
        }
        Entry *o = &out[n];
        memset(o, 0, sizeof(*o));
        if (type == 0xDA) { o->type = 1; kstrcpy(o->name, "system"); }
        else if (type == 0xDB) { o->type = 2; kstrcpy(o->name, "donfs"); }
        else if (type == 0x07) { o->type = 4; kstrcpy(o->name, "exfat"); }
        else if (type == 0xDC) { o->type = 5; kstrcpy(o->name, "guiloader"); }
        else if (type == 0xDD) { o->type = 6; kstrcpy(o->name, "boot"); }
        else { o->type = 3; kstrcpy(o->name, "part"); }
        o->lba = lba;
        o->sectors = secs;
        n++;
    }
    return n;
}

static int gpt_scan(Entry *out, int max) {
    if (!ata::read(1, 1, g_sect)) return 0;
    if (kstrncmp((const char *)g_sect, "EFI PART", 8) != 0) return 0;
    uint64_t entry_lba = rd64(g_sect + 72);
    uint32_t count = rd32(g_sect + 80);
    uint32_t esize = rd32(g_sect + 84);
    if (count > 128) count = 128;
    if (esize < 128 || esize > 512) esize = 128;

    int n = 0;
    uint32_t per_sector = 512 / esize;
    uint32_t total = count;
    for (uint32_t i = 0; i < total && n < max; i++) {
        uint32_t sector_idx = i / per_sector;
        uint32_t slot = i % per_sector;
        if (!ata::read(entry_lba + sector_idx, 1, g_sect)) break;
        const uint8_t *e = g_sect + slot * esize;
        int empty = 1;
        for (int k = 0; k < 16; k++) if (e[k]) { empty = 0; break; }
        if (empty) continue;
        Entry *o = &out[n];
        memset(o, 0, sizeof(*o));
        int is_donfs = 1;
        for (int k = 0; k < 16; k++) if (e[k] != DONFS_GUID[k]) { is_donfs = 0; break; }
        o->type = is_donfs ? 2 : 3;
        utf16_to_ascii(o->name, e + 56, 16);
        if (!o->name[0]) kstrcpy(o->name, is_donfs ? "donfs" : "part");
        o->lba = rd64(e + 32);
        o->sectors = rd64(e + 40) - o->lba + 1;
        n++;
    }
    return n;
}

int scan(Entry *out, int max) {
    if (!ata::present()) return 0;
    if (!ata::read(0, 1, g_mbr)) return 0;
    g_is_gpt = (g_mbr[510] == 0x55 && g_mbr[511] == 0xAA) ? 0 : 0;
    // 有 GPT 保护分区 (0xEE) 就按 GPT 解析
    for (int i = 0; i < 4; i++)
        if (g_mbr[446 + i * 16 + 4] == 0xEE) { g_is_gpt = 1; break; }
    if (g_is_gpt) return gpt_scan(out, max);
    return mbr_scan(out, max);
}

bool gpt() { return g_is_gpt; }

int find_first(uint8_t type, uint64_t *lba, uint64_t *sectors) {
    Entry e[8];
    int n = scan(e, 8);
    for (int i = 0; i < n; i++) {
        if (e[i].type == type) {
            if (lba) *lba = e[i].lba;
            if (sectors) *sectors = e[i].sectors;
            return 1;
        }
    }
    return 0;
}


// EBR 链: 第 1 项是逻辑分区, 第 2 项指向下一个 EBR
static int ext_scan(uint32_t ext_lba, Entry *out, int max, int n) {
    static uint8_t ebr[512];
    uint32_t ebr_lba = ext_lba;
    int guard = 0;
    while (ebr_lba && n < max - 1 && guard++ < 32) {
        if (!ata::read(ebr_lba, 1, ebr)) break;
        if (ebr[510] != 0x55 || ebr[511] != 0xAA) break;
        int next = 0;
        for (int i = 0; i < 2; i++) {
            const uint8_t *e = ebr + 446 + i * 16;
            uint8_t type = e[4];
            uint32_t rel = rd32(e + 8);
            uint32_t secs = rd32(e + 12);
            if (!type || !secs) continue;
            if (i == 0) {
                Entry *o = &out[n];
                memset(o, 0, sizeof(*o));
                if (type == 0xDE) { o->type = 7; kstrcpy(o->name, "donosservice"); }
                else if (type == 0xDF) { o->type = 8; kstrcpy(o->name, "ssd"); }
                else if (type == 0xE0) { o->type = 9; kstrcpy(o->name, "ddr"); }
                else if (type == 0xE1) { o->type = 10; kstrcpy(o->name, "app"); }
                else if (type == 0xE2) { o->type = 11; kstrcpy(o->name, "log"); }
                else if (type == 0xE3) { o->type = 12; kstrcpy(o->name, "swap"); }
                else if (type == 0xE4) { o->type = 13; kstrcpy(o->name, "cache"); }
                else if (type == 0xE5) { o->type = 14; kstrcpy(o->name, "windowsplus"); }
                else if (type == 0xE6) { o->type = 15; kstrcpy(o->name, "media"); }
                else if (type == 0xE7) { o->type = 16; kstrcpy(o->name, "music"); }
                else if (type == 0xE8) { o->type = 17; kstrcpy(o->name, "documents"); }
                else if (type == 0xEA) { o->type = 18; kstrcpy(o->name, "workspace"); }
                else if (type == 0xEB) { o->type = 19; kstrcpy(o->name, "backup"); }
                else if (type == 0xEC) { o->type = 20; kstrcpy(o->name, "tmp"); }
                else if (type == 0xED) { o->type = 21; kstrcpy(o->name, "vm"); }
                else if (type == 0xEE) { o->type = 22; kstrcpy(o->name, "games"); }
                else if (type == 0xEF) { o->type = 23; kstrcpy(o->name, "iso"); }
                else if (type == 0xF0) { o->type = 24; kstrcpy(o->name, "archive"); }
                else if (type == 0xF1) { o->type = 25; kstrcpy(o->name, "share"); }
                else if (type == 0xF2) { o->type = 26; kstrcpy(o->name, "devtools"); }
                else if (type == 0xF3) { o->type = 27; kstrcpy(o->name, "recovery"); }
                else if (type == 0x07) { o->type = 4; kstrcpy(o->name, "exfat"); }
                else { o->type = 3; kstrcpy(o->name, "part"); }
                o->lba = ebr_lba + rel;
                o->sectors = secs;
                n++;
            } else {
                ebr_lba = ext_lba + rel;
                next = 1;
            }
        }
        if (!next) break;
    }
    return n;
}

} // namespace part
