// DONOS 镜像挂载 (dmount) + DXE 程序 + DOSH 脚本
#include "donos.h"

namespace dmount {

static int      g_ok = 0;
static uint32_t g_base = 0;      // 镜像首块 (DONFS 块号)
static uint64_t g_secs = 0;      // 镜像总扇区
static char     g_name[32];

bool open(const char *name) {
    uint32_t blk[13];
    int nb = fs::file_blocks(name, blk, 13);
    if (nb <= 0) return false;
    int size = fs::size(name);
    if (size <= 0) return false;
    // 要求连续: 逐块校验
    for (int i = 1; i < nb; i++) if (blk[i] != blk[0] + (uint32_t)i) return false;
    g_base = blk[0];
    g_secs = (uint64_t)size / 512;
    g_ok = 1;
    kstrcpy(g_name, name);
    return true;
}

void close() { g_ok = 0; g_base = 0; g_secs = 0; g_name[0] = 0; }

bool mounted() { return g_ok != 0; }
const char *name() { return g_name; }
uint64_t sectors() { return g_secs; }

// 镜像内第 lba 个扇区 -> 真实 LBA
bool read(uint64_t lba, int count, void *buf) {
    if (!g_ok) return false;
    if (lba + (uint64_t)count > g_secs) return false;
    return ata::read((uint64_t)g_base * 8 + lba, count, buf);
}

void info() {
    if (!g_ok) { con::puts("no image\n"); return; }
    static uint8_t mbr[512];
    if (!read(0, 1, mbr)) { con::puts("mbr read fail\n"); return; }
    con::printf("img %s %lu sec (%lu MiB)\n", g_name,
                (unsigned long)g_secs, (unsigned long)(g_secs / 2048));
    if (mbr[510] != 0x55 || mbr[511] != 0xAA) { con::puts("  no valid MBR\n"); return; }
    for (int i = 0; i < 4; i++) {
        const uint8_t *e = mbr + 446 + i * 16;
        if (!e[4]) continue;
        uint32_t lba = (uint32_t)e[8] | ((uint32_t)e[9] << 8) | ((uint32_t)e[10] << 16) | ((uint32_t)e[11] << 24);
        uint32_t sec = (uint32_t)e[12] | ((uint32_t)e[13] << 8) | ((uint32_t)e[14] << 16) | ((uint32_t)e[15] << 24);
        con::printf("  p%d type=0x%02x LBA %lu %lu 扇区\n", i + 1,
                    (unsigned)e[4], (unsigned long)lba, (unsigned long)sec);
    }
}

} // namespace dmount

// ---------------- DXE 程序 ----------------
// 格式: "DXE1" + u32 代码长度 + 64 位机器码, 加载到 0x300000 执行
namespace dxe {
int run(const char *name) {
    static char buf[8192];
    int n = fs::read(name, buf, sizeof(buf));
    if (n < 8) { con::printf("dxe: no file %s\n", name); return -1; }
    if (buf[0] != 'D' || buf[1] != 'X' || buf[2] != 'E' || buf[3] != '1') {
        con::printf("dxe: bad magic\n", name);
        return -1;
    }
    unsigned len = (unsigned char)buf[4] | ((unsigned char)buf[5] << 8) |
                   ((unsigned char)buf[6] << 16) | ((unsigned char)buf[7] << 24);
    if (len == 0 || (int)len + 8 > n) { con::puts("dxe: bad len\n"); return -1; }
    unsigned char *dst = (unsigned char *)0x300000;
    for (unsigned i = 0; i < len; i++) dst[i] = (unsigned char)buf[8 + i];
    con::printf("dxe: %s (%u B) -> 0x300000\n", name, len);
    ((void (*)(void))0x300000)();
    con::puts("dxe: ret\n");
    return 0;
}
} // namespace dxe

// ---------------- DOSH 脚本 ----------------
namespace dosh {
int run(const char *name) {
    static char buf[4096];
    int n = fs::read(name, buf, sizeof(buf));
    if (n <= 0) { con::printf("dosh: no file %s\n", name); return -1; }
    char line[160];
    int li = 0, lines = 0;
    for (int i = 0; i <= n; i++) {
        char c = (i < n) ? buf[i] : '\n';
        if (c == '\r') continue;
        if (c == '\n') {
            line[li] = 0;
            li = 0;
            // 跳过空行与注释
            int j = 0;
            while (line[j] == ' ' || line[j] == '\t') j++;
            if (!line[j] || line[j] == '#') continue;
            con::printf("dosh> %s\n", line + j);
            shell::run_line(line + j);
            lines++;
            continue;
        }
        if (li < (int)sizeof(line) - 1) line[li++] = c;
    }
    con::printf("dosh: %s ran %d lines\n", name, lines);
    return 0;
}
} // namespace dosh
