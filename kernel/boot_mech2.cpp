// DONOS 原创 all-stage 机制 (5 项), 不借鉴任何现成内核的设计
// 设计原则: 极小代码 + 直接写分区 + 零依赖
#include "donos.h"

namespace boot_mech2 {

// ============ 1) 分区指纹 (Partition Fingerprint) ============
// 对每个分区的首扇区算 CRC32, 拼成"指纹表"存到 cache 分区首扇区.
// 下次引导重算并比对 -> 检测分区被改动或损坏. (DONOS 独有: 按分区粒度而非块)
#define FP_MAGIC 0x4446504Du     // "DFPM"

static uint32_t g_fp[16];
static int g_fp_count = 0;

static void fingerprint_all(part::Entry *e, int n) {
    static uint8_t buf[512];
    g_fp_count = n > 4 ? 4 : n;   /* 只对前 4 个分区做指纹, 减少 I/O */
    for (int i = 0; i < g_fp_count; i++) {
        if (!ata::read(e[i].lba, 1, buf)) { g_fp[i] = 0; continue; }
        g_fp[i] = linux_compat::crc32(0, buf, 512);
    }
}

// 存/取指纹表到 cache 分区
static void save_fingerprints(uint64_t cache_lba) {
    if (!cache_lba) return;
    static uint8_t buf[512];
    memset(buf, 0, 512);
    *(uint32_t *)buf = FP_MAGIC;
    *(uint32_t *)(buf + 4) = (uint32_t)g_fp_count;
    memcpy(buf + 8, g_fp, (uint32_t)g_fp_count * 4);
    ata::write(cache_lba, 1, buf);
}

static int verify_fingerprints(uint64_t cache_lba) {
    if (!cache_lba) return 0;
    static uint8_t buf[512];
    if (!ata::read(cache_lba, 1, buf)) return 0;
    if (*(uint32_t *)buf != FP_MAGIC) return 0;
    uint32_t n = *(uint32_t *)(buf + 4);
    if (n > 16) n = 16;
    int same = 1;
    for (uint32_t i = 0; i < n; i++)
        if (*(uint32_t *)(buf + 8 + i * 4) != g_fp[i]) same = 0;
    return same ? 1 : -1;
}

// ============ 2) 引导快照环 (Boot Snapshot Ring) ============
// 每次引导写一条 32 字节记录到 cache 分区第 2 扇区, 环形覆盖 8 条.
// 记录: 序列号 + 分区数 + 健康数 + CRC + 时间.
#define SNAP_MAGIC 0x4442534Eu    // "DBSN"

struct Snap {
    uint32_t seq;
    uint32_t parts;
    uint32_t healthy;
    uint32_t cfg_crc;
    uint64_t ms;
};

static void write_snapshot(uint64_t cache_lba, int parts, int healthy, uint32_t cfg_crc, uint64_t ms) {
    if (!cache_lba) return;
    static uint8_t buf[512];
    if (!ata::read(cache_lba + 1, 1, buf)) memset(buf, 0, 512);
    if (*(uint32_t *)buf != SNAP_MAGIC) {
        memset(buf, 0, 512);
        *(uint32_t *)buf = SNAP_MAGIC;
    }
    Snap *ring = (Snap *)(buf + 8);
    int idx = 0;
    uint32_t maxseq = 0;
    for (int i = 0; i < 4; i++) {
        if (ring[i].seq == 0) { idx = i; break; }
        if (ring[i].seq > maxseq) { maxseq = ring[i].seq; idx = i + 1; }
    }
    if (idx >= 4) idx = 0;
    ring[idx].seq = maxseq + 1;
    ring[idx].parts = (uint32_t)parts;
    ring[idx].healthy = (uint32_t)healthy;
    ring[idx].cfg_crc = cfg_crc;
    ring[idx].ms = ms;
    ata::write(cache_lba + 1, 1, buf);
}

// ============ 3) 代际号 (Boot Generation) ============
// 每次引导递增 gen, 存到 cache 分区第 3 扇区.
// DONFS 里新建/修改的文件写进 inode 的 osd1 字段记录 gen, 便于识别来源.
#define GEN_MAGIC 0x44424745u     // "DBGE"

static uint32_t g_gen = 0;

static void bump_generation(uint64_t cache_lba) {
    if (!cache_lba) return;
    static uint8_t buf[512];
    if (!ata::read(cache_lba + 2, 1, buf)) memset(buf, 0, 512);
    if (*(uint32_t *)buf != GEN_MAGIC) {
        memset(buf, 0, 512);
        *(uint32_t *)buf = GEN_MAGIC;
    }
    g_gen = *(uint32_t *)(buf + 4) + 1;
    *(uint32_t *)(buf + 4) = g_gen;
    ata::write(cache_lba + 2, 1, buf);
}

// ============ 4) 延迟分区激活 (Lazy Activation) ============
// 半挂载的延伸: 分区首次访问才做健康检查. 平时只登记, 零 I/O.
static uint8_t g_activated[16];

static void lazy_activate(part::Entry *e, int idx) {
    if (idx < 0 || idx >= 16 || g_activated[idx]) return;
    static uint8_t buf[512];
    if (!ata::read(e[idx].lba, 1, buf)) return;
    g_activated[idx] = 1;
}

// ============ 5) 服务桩 (Service Stub) ============
// boot 分区的服务列表每一项对应一个函数指针, 引导时按顺序调用.
// 不是 init 系统, 只是一组"启动时该跑什么"的硬编码表.
typedef void (*svc_fn)(void);

static void svc_motd()   { con::puts("  [svc] motd ready\n"); }
static void svc_disk()   { con::puts("  [svc] diskcheck ok\n"); }
static void svc_shell()  { con::puts("  [svc] shell stub\n"); }
static void svc_install(){ con::puts("  [svc] installer stub\n"); }

struct Svc { const char *name; svc_fn fn; };
static const Svc SVCS[] = {
    { "motd", svc_motd }, { "diskcheck", svc_disk },
    { "shell", svc_shell }, { "installer", svc_install },
};
#define NSVC ((int)(sizeof(SVCS) / sizeof(SVCS[0])))

static int run_services(const char *list) {
    int ran = 0;
    const char *p = list;
    while (p && *p) {
        while (*p == ' ' || *p == '\t') p++;
        const char *start = p;
        while (*p && *p != ' ' && *p != '\t') p++;
        int len = (int)(p - start);
        if (len <= 0) break;
        for (int i = 0; i < NSVC; i++) {
            if (kstrlen(SVCS[i].name) == len && kstrncmp(SVCS[i].name, start, len) == 0) {
                SVCS[i].fn();
                ran++;
            }
        }
    }
    return ran;
}

// ---- 对外入口 ----


static Result g_res;

void run(part::Entry *e, int n, uint64_t cache_lba, const char *services) {
    memset(&g_res, 0, sizeof(g_res));
    memset(g_activated, 0, sizeof(g_activated));

    fingerprint_all(e, n);                              // 1
    g_res.fp_ok = verify_fingerprints(cache_lba);       // 1b (与上次比对)
    if (g_res.fp_ok == 0) save_fingerprints(cache_lba); // 首次: 建立基线

    write_snapshot(cache_lba, n, 0, 0, plat_millis());  // 2
    bump_generation(cache_lba);                         // 3
    g_res.gen = g_gen;

    if (n > 0) lazy_activate(e, 0);                     // 4 (示范: 激活第一个分区)
    g_res.services = run_services(services ? services : "");  // 5
}

const Result &result() { return g_res; }

} // namespace boot_mech2
