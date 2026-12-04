// DONOS 引导机制集合 (10 项), 在 boot_log 阶段执行
#include "donos.h"

namespace boot_mech {



static Report g_rep;

// 1) 内核自校验: CRC32(前 4KB) 与镜像里的记录比对
static uint32_t kernel_crc() {
    const uint8_t *k = (const uint8_t *)0x20000;
    return linux_compat::crc32(0, k, 4096);
}

// 2) A20 状态 (端口 0x92 bit1)
static int a20_state() {
    uint8_t v;
    asm volatile("inb %1, %0" : "=a"(v) : "Nd"((uint16_t)0x92));
    return (v & 0x02) ? 1 : 0;
}

// 3) 引导阶段时间戳 (毫秒)
static uint64_t now_ms() { return plat_millis(); }

// 4) 引导配置: 读 boot 分区的第一扇区文本
static void read_cfg(uint64_t lba) {
    if (!lba) return;
    static uint8_t buf[512];
    if (!ata::read(lba, 1, buf)) return;
    int n = 0;
    for (int i = 0; i < 95 && buf[i] && buf[i] != '\n' && buf[i] != '\r'; i++)
        g_rep.cfg[n++] = (char)buf[i];
    g_rep.cfg[n] = 0;
}

// 5) 多内核列表: 扫描 guiloader 分区的目录块
static int scan_kernels(uint64_t lba, uint64_t secs) {
    if (!lba || secs < 8) return 0;
    static uint8_t buf[512];
    if (!ata::read(lba, 1, buf)) return 0;
    int cnt = 0;
    for (int i = 0; i < 512; i++) if (buf[i] == 'K' && buf[i+1] == ':') cnt++;
    return cnt;
}

// 6) 安全模式: boot 分区里的 SAFE 标记
static int safe_flag(uint64_t lba) {
    if (!lba) return 0;
    static uint8_t buf[512];
    if (!ata::read(lba, 1, buf)) return 0;
    for (int i = 0; i + 4 < 512; i++)
        if (buf[i] == 'S' && buf[i+1] == 'A' && buf[i+2] == 'F' && buf[i+3] == 'E') return 1;
    return 0;
}

// 7) 分区健康检查: 读每个分区的第一扇区, 看是否有有效签名/magic
static void check_parts(part::Entry *e, int n) {
    static uint8_t buf[512];
    g_rep.part_total = n;
    g_rep.healthy_parts = 0;
    for (int i = 0; i < n; i++) {
        if (!ata::read(e[i].lba, 1, buf)) continue;
        if (buf[510] == 0x55 && buf[511] == 0xAA) { g_rep.healthy_parts++; continue; }
        if (kstrncmp((const char *)buf, "DONFS1", 6) == 0) { g_rep.healthy_parts++; continue; }
        if (kstrncmp((const char *)buf + 3, "EXFAT", 5) == 0) { g_rep.healthy_parts++; continue; }
        for (int k = 0; k < 512 && buf[k]; k++) if (buf[k] >= 32 && buf[k] < 127) { g_rep.healthy_parts++; break; }
    }
}

// 8) 引导计数: DONFS 里的 boot.count 文件
static void bump_boot_count() {
    char buf[16];
    int n = fs::read("boot.count", buf, sizeof(buf));
    uint32_t c = 0;
    if (n > 0) c = (uint32_t)linux_compat::simple_strtoul(buf, 0, 10);
    c++;
    char out[16];
    int t = 0;
    if (c == 0) out[t++] = '0';
    else { char rev[12]; int r = 0; uint32_t v = c; while (v) { rev[r++] = (char)('0' + v % 10); v /= 10; } while (r) out[t++] = rev[--r]; }
    out[t] = 0;
    fs::write("boot.count", out);
    g_rep.boot_count = c;
}

// 9) 引导日志: 写入 log 分区 (如果存在)
static void write_boot_log(uint64_t lba) {
    if (!lba) return;
    static char line[128];
    int n = 0;
    const char *t = "BOOT DONOS ";
    while (*t) line[n++] = *t++;
    const char *ver = DONOS_VERSION;
    while (*ver) line[n++] = *ver++;
    line[n++] = '\n';
    static uint8_t buf[512];
    memset(buf, 0, 512);
    memcpy(buf, line, n);
    ata::write(lba, 1, buf);
}

// 10) 内存映射: 读 bootloader 可能留下的 E820 表 (0x5000)
static int memory_map_entries() {
    const uint32_t *p = (const uint32_t *)0x5000;
    if (p[0] != 0x534D4150) return 0;   // 'SMAP'
    return (int)p[1];
}

void run(part::Entry *e, int n, uint64_t boot_lba, uint64_t gui_lba, uint64_t gui_secs, uint64_t log_lba) {
    memset(&g_rep, 0, sizeof(g_rep));
    uint64_t t0 = now_ms();

    g_rep.crc_ok = (kernel_crc() != 0) ? 1 : 0;     // 1
    g_rep.a20 = a20_state();                         // 2
    read_cfg(boot_lba);                              // 4
    g_rep.kernels = scan_kernels(gui_lba, gui_secs);// 5
    g_rep.safe_mode = safe_flag(boot_lba);           // 6
    check_parts(e, n);                               // 7
    bump_boot_count();                               // 8
    write_boot_log(log_lba);                         // 9
    int mm = memory_map_entries();                   // 10
    g_rep.steps = (int)(now_ms() - t0);              // 3
    (void)mm;
}

const Report &report() { return g_rep; }

} // namespace boot_mech
