// DONOS NVMe 驱动 (M.2 NVMe): Admin 队列 + 单个 IO 队列, 轮询完成
#include "donos.h"

namespace nvme {

static volatile uint8_t *g_reg = 0;

static uint64_t rd64(uint32_t off) { return *(volatile uint64_t *)(g_reg + off); }
static uint32_t rd32(uint32_t off) { return *(volatile uint32_t *)(g_reg + off); }
static void wr32(uint32_t off, uint32_t v) { *(volatile uint32_t *)(g_reg + off) = v; }
static void wr64(uint32_t off, uint64_t v) { *(volatile uint64_t *)(g_reg + off) = v; }

static uint8_t g_asq[4096] __attribute__((aligned(4096)));
static uint8_t g_acq[4096] __attribute__((aligned(4096)));
static uint8_t g_ioq[8192] __attribute__((aligned(4096)));
static uint8_t g_ioc[4096] __attribute__((aligned(4096)));
static uint8_t g_data[4096] __attribute__((aligned(4096)));

static int g_ready = 0;
static uint64_t g_sectors = 0;
static int g_asq_tail = 0, g_acq_head = 0, g_cq_phase = 1;
static int g_sq_tail = 0, g_cq_head = 0, g_io_phase = 1;
static uint32_t g_sqid = 1;

static void copy64(uint8_t *dst, uint64_t v) {
    for (int i = 0; i < 8; i++) dst[i] = (uint8_t)(v >> (i * 8));
}

static int admin_cmd(uint8_t opcode, uint32_t nsid, uint64_t prp1, uint32_t cdw10, uint32_t cdw11) {
    uint8_t *cmd = g_asq + (g_asq_tail % 64) * 64;
    memset(cmd, 0, 64);
    cmd[0] = opcode;
    cmd[4] = 0; cmd[5] = 0; cmd[6] = 0; cmd[7] = 0;   // CID
    cmd[4] = (uint8_t)(nsid); cmd[5] = (uint8_t)(nsid >> 8);
    cmd[6] = (uint8_t)(nsid >> 16); cmd[7] = (uint8_t)(nsid >> 24);
    copy64(cmd + 24, prp1);
    cmd[40] = (uint8_t)cdw10; cmd[41] = (uint8_t)(cdw10 >> 8);
    cmd[42] = (uint8_t)(cdw10 >> 16); cmd[43] = (uint8_t)(cdw10 >> 24);
    cmd[44] = (uint8_t)cdw11; cmd[45] = (uint8_t)(cdw11 >> 8);
    cmd[46] = (uint8_t)(cdw11 >> 16); cmd[47] = (uint8_t)(cdw11 >> 24);
    g_asq_tail++;
    wr32(0x1000, (uint32_t)g_asq_tail);                 // doorbell ASQ tail

    for (int i = 0; i < 1000000; i++) {
        uint8_t *cqe = g_acq + (g_acq_head % 64) * 16;
        uint16_t st = *(volatile uint16_t *)(cqe + 14);
        if (((st >> 15) & 1) == g_cq_phase) {
            g_acq_head++;
            wr32(0x1004, (uint32_t)g_acq_head);          // ACQ head doorbell
            g_cq_phase ^= 1;
            if ((st >> 1) & 0x7F) return 0;
            return 1;
        }
    }
    return 0;
}

static int io_cmd(uint8_t opcode, uint64_t slba, uint32_t nlb, uint64_t prp1, int write) {
    uint8_t *cmd = g_ioq + (g_sq_tail % 64) * 64;
    memset(cmd, 0, 64);
    cmd[0] = opcode;
    cmd[4] = 1; cmd[5] = 0; cmd[6] = 0; cmd[7] = 0;      // NSID = 1
    copy64(cmd + 24, prp1);
    copy64(cmd + 40, slba);                              // dword10-11
    cmd[48] = (uint8_t)(nlb & 0xFF);
    cmd[49] = (uint8_t)((nlb >> 8) & 0xFF);
    g_sq_tail++;
    wr32(0x1000 + 0x1000 + 0, (uint32_t)g_sq_tail);      // SQ tail doorbell (qid 1 在 0x1000 之后)

    for (int i = 0; i < 1000000; i++) {
        uint8_t *cqe = g_ioc + (g_cq_head % 64) * 16;
        uint16_t st = *(volatile uint16_t *)(cqe + 14);
        if (((st >> 15) & 1) == g_io_phase) {
            g_cq_head++;
            wr32(0x1000 + 0x1000 + 4, (uint32_t)g_cq_head);
            g_io_phase ^= 1;
            if ((st >> 1) & 0x7F) return 0;
            (void)write;
            return 1;
        }
    }
    return 0;
}

bool init() {
    uint8_t bus, dev, fn;
    if (!pci::find_class(0x01, 0x08, 0x02, &bus, &dev, &fn)) return false;
    pci::enable_device(bus, dev, fn);
    uint32_t bar0 = pci::bar(bus, dev, fn, 0);
    if (!bar0) return false;
    g_reg = (volatile uint8_t *)(uintptr_t)bar0;

    // 复位/关闭
    wr32(0x14, 0);
    for (volatile int i = 0; i < 100000; i++) {}
    if (rd32(0x1C) & 1) return false;

    // Admin 队列: 64 项
    memset(g_asq, 0, sizeof(g_asq));
    memset(g_acq, 0, sizeof(g_acq));
    wr32(0x24, (64 - 1) | ((64 - 1) << 16));             // AQA
    wr64(0x28, (uint64_t)(uintptr_t)g_asq);              // ASQ
    wr64(0x30, (uint64_t)(uintptr_t)g_acq);              // ACQ

    // CC: EN=1, CSS=0, MPS=0, IOSQES=6, IOCQES=4
    wr32(0x14, (1u << 0) | (6u << 16) | (4u << 20));
    for (int i = 0; i < 1000000; i++) {
        if (rd32(0x1C) & 1) break;
        if (!(rd32(0x14) & 1)) break;
    }
    if (!(rd32(0x1C) & 1)) return false;

    // Identify controller (CNS=1, PRP1 = g_data)
    if (!admin_cmd(0x06, 0, (uint64_t)(uintptr_t)g_data, 1, 0)) return false;

    // 创建 IO CQ (qid 1, 64 项)
    memset(g_ioc, 0, sizeof(g_ioc));
    if (!admin_cmd(0x05, 0, (uint64_t)(uintptr_t)g_ioc, (1u << 16) | (64 - 1), 1)) return false;
    // 创建 IO SQ (qid 1, 64 项)
    memset(g_ioq, 0, sizeof(g_ioq));
    if (!admin_cmd(0x01, 0, (uint64_t)(uintptr_t)g_ioq, (1u << 16) | (64 - 1), 1)) return false;

    // Identify namespace (CNS=0, NSID=1)
    if (!admin_cmd(0x06, 1, (uint64_t)(uintptr_t)g_data, 0, 0)) return false;
    uint64_t nsze = 0;
    for (int i = 7; i >= 0; i--) nsze = (nsze << 8) | g_data[i];
    if (!nsze) nsze = 128ull * 1024 * 1024 * 1024 / 512;

    g_sectors = nsze;
    g_ready = 1;
    return true;
}

uint64_t sectors() { return g_sectors; }

bool read(uint64_t lba, uint8_t count, void *buf) {
    if (!g_ready) return false;
    uint8_t *p = (uint8_t *)buf;
    for (uint8_t done = 0; done < count; ) {
        uint8_t n = (uint8_t)(count - done);
        if (n > 8) n = 8;
        if (!io_cmd(0x02, lba + done, n - 1, (uint64_t)(uintptr_t)g_data, 0)) return false;
        memcpy(p + (uint32_t)done * 512, g_data, (uint32_t)n * 512);
        done = (uint8_t)(done + n);
    }
    return true;
}

bool write(uint64_t lba, uint8_t count, const void *buf) {
    if (!g_ready) return false;
    const uint8_t *p = (const uint8_t *)buf;
    for (uint8_t done = 0; done < count; ) {
        uint8_t n = (uint8_t)(count - done);
        if (n > 8) n = 8;
        memcpy(g_data, p + (uint32_t)done * 512, (uint32_t)n * 512);
        if (!io_cmd(0x01, lba + done, n - 1, (uint64_t)(uintptr_t)g_data, 1)) return false;
        done = (uint8_t)(done + n);
    }
    return true;
}

} // namespace nvme
