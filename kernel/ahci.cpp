// DONOS AHCI (SATA / M.2 SATA) 驱动 —— DMA 读写, 单端口单命令槽
#include "donos.h"


namespace ahci {

static const uint32_t Px_OFF = 0x100;
static const uint32_t Px_SZ  = 0x80;

static volatile uint8_t *g_mmio = 0;

static uint32_t rd(uint32_t off) { return *(volatile uint32_t *)(g_mmio + off); }
static void wr(uint32_t off, uint32_t v) { *(volatile uint32_t *)(g_mmio + off) = v; }

// 端口结构
struct Port {
    uint32_t clb, clbu, fb, fbu;
    uint32_t is, ie, cmd, rsv, tfd, sig, ssts, sctl, serr, sact, ci;
};

// 对齐内存
static uint8_t g_cmd_list[1024] __attribute__((aligned(1024)));
static uint8_t g_fis[256] __attribute__((aligned(256)));
static uint8_t g_cmd_tbl[256] __attribute__((aligned(128)));
static uint8_t g_buf[4096] __attribute__((aligned(4096)));

static int g_port = -1;
static uint64_t g_sectors = 0;

static int wait_ci_clear(int port, int timeout_ms) {
    for (int i = 0; i < timeout_ms * 100; i++) {
        if (!(rd(Px_OFF + port * Px_SZ + 0x38) & 1)) return 1;
        for (volatile int k = 0; k < 1000; k++) {}
    }
    return 0;
}

static int port_ready(int port) {
    uint32_t ssts = rd(Px_OFF + port * Px_SZ + 0x28);
    uint32_t det = ssts & 0xF;
    return det == 3;   // 设备已连接且通信正常
}

static int setup_port(int port) {
    if (!port_ready(port)) return 0;
    uint32_t sig = rd(Px_OFF + port * Px_SZ + 0x24);
    if (sig != 0x00000101) return 0;     // 需要 ATA 签名

    // 停端口
    wr(Px_OFF + port * Px_SZ + 0x18, rd(Px_OFF + port * Px_SZ + 0x18) & ~0x1);   // ST=0
    wr(Px_OFF + port * Px_SZ + 0x18, rd(Px_OFF + port * Px_SZ + 0x18) & ~0x10);  // FRE=0
    for (int i = 0; i < 100000 && (rd(Px_OFF + port * Px_SZ + 0x18) & 0x8000); i++) {}

    uint32_t clb = (uint32_t)(uintptr_t)g_cmd_list;
    uint32_t fb  = (uint32_t)(uintptr_t)g_fis;
    wr(Px_OFF + port * Px_SZ + 0x00, clb);
    wr(Px_OFF + port * Px_SZ + 0x04, 0);
    wr(Px_OFF + port * Px_SZ + 0x08, fb);
    wr(Px_OFF + port * Px_SZ + 0x0C, 0);
    wr(Px_OFF + port * Px_SZ + 0x10, 0xFFFFFFFF);   // IS
    wr(Px_OFF + port * Px_SZ + 0x14, 0);            // IE
    wr(Px_OFF + port * Px_SZ + 0x18, 0x10);         // FRE=1
    wr(Px_OFF + port * Px_SZ + 0x18, 0x11);         // ST=1
    wr(Px_OFF + port * Px_SZ + 0x38, 0);            // CI
    for (volatile int i = 0; i < 200000; i++) {}     // 等端口就绪
    return 1;
}

static int issue_cmd(int port, uint8_t cmd, int write, uint64_t lba, uint8_t count, void *data) {
    if (!wait_ci_clear(port, 2000)) return 0;

    // command header (slot 0)
    uint8_t *hdr = g_cmd_list;
    memset(hdr, 0, 32);
    hdr[0] = 0x05;                     // CFL = 5 (20 字节 H2D FIS)
    hdr[1] = 0x80;                     // C=1
    if (write) hdr[0] |= 0x40;         // W=1 表示写
    hdr[2] = (uint8_t)count;           // PRDT 项数
    uint32_t ctba = (uint32_t)(uintptr_t)g_cmd_tbl;
    hdr[8] = (uint8_t)ctba; hdr[9] = (uint8_t)(ctba >> 8);
    hdr[10] = (uint8_t)(ctba >> 16); hdr[11] = (uint8_t)(ctba >> 24);
    hdr[12] = 0; hdr[13] = 0; hdr[14] = 0; hdr[15] = 0;

    // command table: FIS at 0, PRDT at 0x80
    memset(g_cmd_tbl, 0, 256);
    uint8_t *fis = g_cmd_tbl;
    fis[0] = 0x27;                     // FIS type
    fis[1] = 0x80;                     // C=1
    fis[2] = cmd;                      // 0x25/0x35/0xEC
    fis[3] = 0x80;                     // A=1
    fis[4] = (uint8_t)(lba);
    fis[5] = (uint8_t)(lba >> 8);
    fis[6] = (uint8_t)(lba >> 16);
    fis[7] = 0;
    fis[8] = (uint8_t)(lba >> 24);
    fis[9] = (uint8_t)(lba >> 32);
    fis[10] = (uint8_t)(lba >> 40);
    fis[11] = 0;
    fis[12] = count & 0xFF;
    fis[13] = 0;
    fis[14] = 0;

    uint32_t dbaddr = (uint32_t)(uintptr_t)data;
    uint8_t *prdt = g_cmd_tbl + 0x80;
    prdt[0] = (uint8_t)dbaddr; prdt[1] = (uint8_t)(dbaddr >> 8);
    prdt[2] = (uint8_t)(dbaddr >> 16); prdt[3] = (uint8_t)(dbaddr >> 24);
    prdt[4] = 0; prdt[5] = 0; prdt[6] = 0; prdt[7] = 0;
    uint32_t bytes = (uint32_t)count * 512 - 1;
    prdt[8] = (uint8_t)bytes; prdt[9] = (uint8_t)(bytes >> 8);
    prdt[10] = (uint8_t)(bytes >> 16); prdt[11] = (uint8_t)(bytes >> 24);

    wr(Px_OFF + port * Px_SZ + 0x38, 1);       // CI = slot0
    if (!wait_ci_clear(port, 2000)) return 0;
    uint32_t tfd = rd(Px_OFF + port * Px_SZ + 0x20);
    if (tfd & 0x01) return 0;                   // ERR
    return 1;
}

bool init() {
    uint8_t bus, dev, fn;
    if (!pci::find_class(0x01, 0x06, 0x01, &bus, &dev, &fn)) {
        con::puts("ahci: no controller\n");
        return false;
    }
    con::printf("ahci: pci %d:%d.%d\n", bus, dev, fn);
    pci::enable_device(bus, dev, fn);
    uint32_t abar = pci::bar(bus, dev, fn, 5);
    con::printf("ahci: abar=0x%x\n", abar);
    if (!abar) return false;
    g_mmio = (volatile uint8_t *)(uintptr_t)abar;

    // AHCI 使能
    wr(0x04, rd(0x04) | 0x80000000u);
    for (volatile int i = 0; i < 100000; i++) {}

    uint32_t pi = rd(0x0C);
    con::printf("ahci: cap=0x%x pi=0x%x\n", rd(0x00), pi);
    for (int p = 0; p < 32; p++) {
        if (!(pi & (1u << p))) continue;
        uint32_t ssts = rd(Px_OFF + p * Px_SZ + 0x28);
        con::printf("ahci: port %d ssts=0x%x sig=0x%x\n", p, ssts, rd(Px_OFF + p * Px_SZ + 0x24));
        if (setup_port(p)) { g_port = p; break; }
    }
    if (g_port < 0) { con::puts("ahci: no usable port\n"); return false; }

    // 用 READ DMA EXT 探测容量: 读 LBA 0, 再读 identify 不方便, 先按 1 TiB 上限
    g_sectors = 0;
    // IDENTIFY DEVICE (0xEC, DMA 到 g_buf)
    if (issue_cmd(g_port, 0xEC, 0, 0, 1, g_buf)) {
        uint16_t *id = (uint16_t *)g_buf;
        uint64_t lba48 = ((uint64_t)id[103] << 48) | ((uint64_t)id[102] << 32) |
                         ((uint64_t)id[101] << 16) | id[100];
        uint32_t lba28 = ((uint32_t)id[61] << 16) | id[60];
        g_sectors = lba48 ? lba48 : lba28;
    }
    if (!g_sectors) {
        // 退化: 读 LBA 0 成功就按 64 MiB 估
        if (issue_cmd(g_port, 0x25, 0, 0, 1, g_buf)) g_sectors = 64ull * 1024 * 1024 / 512;
    }
    return g_sectors > 0;
}

int port() { return g_port; }
uint64_t sectors() { return g_sectors; }

bool read(uint64_t lba, uint8_t count, void *buf) {
    if (g_port < 0) return false;
    uint8_t *p = (uint8_t *)buf;
    for (uint8_t done = 0; done < count; ) {
        uint8_t n = (uint8_t)(count - done);
        if (n > 8) n = 8;                          // 每次 <= 4 KiB
        if (!issue_cmd(g_port, 0x25, 0, lba + done, n, g_buf)) return false;
        memcpy(p + (uint32_t)done * 512, g_buf, (uint32_t)n * 512);
        done = (uint8_t)(done + n);
    }
    return true;
}

bool write(uint64_t lba, uint8_t count, const void *buf) {
    if (g_port < 0) return false;
    const uint8_t *p = (const uint8_t *)buf;
    for (uint8_t done = 0; done < count; ) {
        uint8_t n = (uint8_t)(count - done);
        if (n > 8) n = 8;
        memcpy(g_buf, p + (uint32_t)done * 512, (uint32_t)n * 512);
        if (!issue_cmd(g_port, 0x35, 1, lba + done, n, g_buf)) return false;
        done = (uint8_t)(done + n);
    }
    return true;
}

} // namespace ahci
