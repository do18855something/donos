// XHCI (USB 3.0) 命令环 + 端口复位 + Enable Slot
// 目标: 打通"命令环写 TRB -> 事件环收 Command Completion"这条通路
#include "donos.h"

namespace xhci {

#define XHCI_CAPLENGTH   0x00
#define XHCI_HCSPARAMS1  0x04
#define XHCI_HCSPARAMS2  0x08
#define XHCI_DBOFF       0x14
#define XHCI_RTSOFF      0x18

#define XHCI_USBCMD      0x00
#define XHCI_USBSTS      0x04
#define XHCI_CRCR        0x18
#define XHCI_DCBAAP      0x30
#define XHCI_CONFIG      0x38
#define XHCI_PORTSC      0x400

#define CMD_ENABLE_SLOT  0x09
#define CMD_ADDR_DEV     0x0B
#define EVT_CMD_COMPLETE 0x21
#define EVT_PORT_STATUS  0x22

struct Trb {
    uint64_t param;
    uint32_t status;
    uint32_t control;
} __attribute__((packed));

static uintptr_t g_mmio = 0;
static uint32_t g_op = 0, g_rt = 0, g_db = 0;
static uint32_t g_ports = 0;

// 固定内存
static uint8_t g_cmd_ring[4096] __attribute__((aligned(4096)));
static uint8_t g_evt_ring[4096] __attribute__((aligned(4096)));
static uint8_t g_erst[64] __attribute__((aligned(64)));
static uint8_t g_dcbaa[256] __attribute__((aligned(64)));

static int g_cmd_idx = 0, g_evt_idx = 0;
static int g_cycle = 1;
static int g_ok = 0;

static inline uint32_t rd32(uintptr_t base, uint32_t off) {
    return *(volatile uint32_t *)(base + off);
}
static inline void wr32(uintptr_t base, uint32_t off, uint32_t v) {
    *(volatile uint32_t *)(base + off) = v;
}
static inline void wr64(uintptr_t base, uint32_t off, uint64_t v) {
    *(volatile uint64_t *)(base + off) = v;
}

static void ring_doorbell(uint32_t slot, uint32_t target) {
    wr32(g_mmio, g_db + slot * 4, target);
}

// 写一条命令 TRB, 返回命令完成事件的 status
static int send_cmd(uint32_t type, uint64_t param, uint32_t status) {
    Trb *t = (Trb *)g_cmd_ring + g_cmd_idx;
    memset(t, 0, sizeof(*t));
    t->param = param;
    t->status = status;
    t->control = (type << 10) | (uint32_t)g_cycle;
    g_cmd_idx = (g_cmd_idx + 1) % 64;
    ring_doorbell(0, 1);                    // host controller doorbell

    for (int i = 0; i < 200000; i++) {
        Trb *e = (Trb *)g_evt_ring + g_evt_idx;
        uint32_t ctrl = e->control;
        if ((ctrl & 0x1) == (uint32_t)g_cycle) {
            uint32_t evt = (ctrl >> 10) & 0x3F;
            int code = (int)((e->status >> 24) & 0xFF);
            g_evt_idx = (g_evt_idx + 1) % 64;
            if (g_evt_idx == 0) g_cycle ^= 1;
            // 更新 ERDP
            wr64(g_mmio, g_rt + 0x18, (uint64_t)(uintptr_t)g_evt_ring + g_evt_idx * 16);
            if (evt == EVT_CMD_COMPLETE) return code;
        }
        for (volatile int k = 0; k < 1000; k++) {}
    }
    return -1;
}

bool init() {
    uint8_t bus, dev, fn;
    if (!pci::find_class(0x0C, 0x03, 0x30, &bus, &dev, &fn)) return false;
    pci::enable_device(bus, dev, fn);
    uint32_t bar0 = pci::bar(bus, dev, fn, 0);
    if (!bar0) return false;
    g_mmio = bar0;

    uint8_t caplen = *(volatile uint8_t *)(g_mmio + XHCI_CAPLENGTH);
    g_op = caplen;
    g_rt = rd32(g_mmio, XHCI_RTSOFF) & ~0x1Fu;
    g_db = rd32(g_mmio, XHCI_DBOFF) & ~0x3u;
    g_ports = (rd32(g_mmio, XHCI_HCSPARAMS1) >> 24) & 0xFF;

    // 停止控制器
    wr32(g_mmio, g_op + XHCI_USBCMD, 0);
    for (volatile int i = 0; i < 100000; i++) {}

    memset(g_cmd_ring, 0, sizeof(g_cmd_ring));
    memset(g_evt_ring, 0, sizeof(g_evt_ring));
    memset(g_dcbaa, 0, sizeof(g_dcbaa));

    // 事件环: ERST 一项
    memset(g_erst, 0, sizeof(g_erst));
    *(uint32_t *)(g_erst + 4) = 64;                       // ring size
    *(uint64_t *)(g_erst + 8) = (uint64_t)(uintptr_t)g_evt_ring;

    wr64(g_mmio, g_rt + 0x10, (uint64_t)(uintptr_t)g_erst);   // ERSTBA
    wr32(g_mmio, g_rt + 0x14, 1);                            // ERSTSZ
    wr64(g_mmio, g_rt + 0x18, (uint64_t)(uintptr_t)g_evt_ring);   // ERDP

    // 命令环
    wr64(g_mmio, g_op + XHCI_CRCR, ((uint64_t)(uintptr_t)g_cmd_ring) | 1);
    // DCBAA
    wr64(g_mmio, g_op + XHCI_DCBAAP, (uint64_t)(uintptr_t)g_dcbaa);
    // CONFIG: 启用 32 个槽
    wr32(g_mmio, g_op + XHCI_CONFIG, 32);

    // 启动
    wr32(g_mmio, g_op + XHCI_USBCMD, 1);
    for (volatile int i = 0; i < 200000; i++) {
        if (!(rd32(g_mmio, g_op + XHCI_USBSTS) & 1)) break;   // HCH
    }

    // 端口复位 + Enable Slot
    int slot = -1;
    for (int p = 1; p <= g_ports && slot < 0; p++) {
        uint32_t portsc = rd32(g_mmio, g_op + XHCI_PORTSC + (uint32_t)(p - 1) * 0x10);
        if (!(portsc & 1)) continue;                       // 无设备
        // 复位端口
        wr32(g_mmio, g_op + XHCI_PORTSC + (uint32_t)(p - 1) * 0x10, portsc | (1u << 4));
        for (int i = 0; i < 200000; i++) {
            portsc = rd32(g_mmio, g_op + XHCI_PORTSC + (uint32_t)(p - 1) * 0x10);
            if (!(portsc & (1u << 4))) break;
        }
        int code = send_cmd(CMD_ENABLE_SLOT, 0, 0);
        if (code == 1) {                                    // success
            slot = p;                                       // 简化: 用端口号当槽号
        }
        break;
    }

    g_ok = (slot > 0);
    return g_ok;
}

bool ok() { return g_ok; }
int ports() { return g_ports; }

} // namespace xhci
