// Intel 82540EM (e1000) 网卡驱动: MMIO + 描述符环收发包
#include "donos.h"

namespace e1000 {

#define REG_CTRL   0x0000
#define REG_STATUS 0x0008
#define REG_RCTL   0x0100
#define REG_TCTL   0x0400
#define REG_RDBAL  0x2800
#define REG_RDBAH  0x2804
#define REG_RDLEN  0x2808
#define REG_RDH    0x2810
#define REG_RDT    0x2818
#define REG_TDBAL  0x3800
#define REG_TDBAH  0x3804
#define REG_TDLEN  0x3808
#define REG_TDH    0x3810
#define REG_TDT    0x3818
#define REG_RAL    0x5400
#define REG_RAH    0x5404

#define TX_DESC 8
#define RX_DESC 8
#define BUF_SIZE 2048

struct TxDesc {
    uint64_t addr;
    uint16_t length;
    uint8_t  cso;
    uint8_t  cmd;
    uint8_t  status;
    uint8_t  css;
    uint16_t special;
} __attribute__((packed));

struct RxDesc {
    uint64_t addr;
    uint16_t length;
    uint16_t csum;
    uint8_t  status;
    uint8_t  errors;
    uint16_t special;
} __attribute__((packed));

static volatile uint8_t *g_mmio = 0;
static TxDesc *g_tx = 0;
static RxDesc *g_rx = 0;
static uint8_t g_tx_buf[TX_DESC][BUF_SIZE] __attribute__((aligned(64)));
static uint8_t g_rx_buf[RX_DESC][BUF_SIZE] __attribute__((aligned(64)));
static int g_tx_head = 0;
static uint8_t g_mac[6];
static int g_ok = 0;

static inline uint32_t rd(uint32_t off) { return *(volatile uint32_t *)(g_mmio + off); }
static inline void wr(uint32_t off, uint32_t v) { *(volatile uint32_t *)(g_mmio + off) = v; }

bool present() { return g_ok; }
const uint8_t *mac() { return g_mac; }

bool init() {
    uint8_t bus, dev, fn;
    // 82540EM: 0x100E, 82545EM: 0x100F, 82574L: 0x10D3
    int found = 0;
    for (int b = 0; b < 256 && !found; b++)
        for (int d = 0; d < 32 && !found; d++)
            for (int f = 0; f < 8 && !found; f++) {
                if (pci::read16((uint8_t)b, (uint8_t)d, (uint8_t)f, 0) == 0x8086) {
                    uint16_t did = pci::read16((uint8_t)b, (uint8_t)d, (uint8_t)f, 2);
                    if (did == 0x100E || did == 0x100F || did == 0x10D3) {
                        bus = (uint8_t)b; dev = (uint8_t)d; fn = (uint8_t)f;
                        found = 1;
                    }
                }
            }
    if (!found) return false;
    (void)bus; (void)dev; (void)fn;
    pci::enable_device(bus, dev, fn);
    uint32_t bar0 = pci::bar(bus, dev, fn, 0);
    if (!bar0) return false;
    g_mmio = (volatile uint8_t *)(uintptr_t)bar0;

    // MAC
    uint32_t ral = rd(REG_RAL), rah = rd(REG_RAH);
    g_mac[0] = (uint8_t)ral; g_mac[1] = (uint8_t)(ral >> 8);
    g_mac[2] = (uint8_t)(ral >> 16); g_mac[3] = (uint8_t)(ral >> 24);
    g_mac[4] = (uint8_t)rah; g_mac[5] = (uint8_t)(rah >> 8);

    // 复位
    wr(REG_CTRL, rd(REG_CTRL) | (1u << 26));   // RST
    for (volatile int i = 0; i < 100000; i++) {}
    while (rd(REG_CTRL) & (1u << 26)) {}

    // 描述符环
    g_tx = (TxDesc *)0x200000;    // 固定内存 (2 MiB 处)
    g_rx = (RxDesc *)0x201000;
    memset(g_tx, 0, sizeof(TxDesc) * TX_DESC);
    memset(g_rx, 0, sizeof(RxDesc) * RX_DESC);
    for (int i = 0; i < TX_DESC; i++) g_tx[i].addr = (uint64_t)(uintptr_t)g_tx_buf[i];
    for (int i = 0; i < RX_DESC; i++) g_rx[i].addr = (uint64_t)(uintptr_t)g_rx_buf[i];

    wr(REG_TDBAL, (uint32_t)(uintptr_t)g_tx);
    wr(REG_TDBAH, 0);
    wr(REG_TDLEN, sizeof(TxDesc) * TX_DESC);
    wr(REG_TDH, 0);
    wr(REG_TDT, 0);
    wr(REG_TCTL, (1u << 1) | (1u << 3) | (0x10 << 4) | (0x40 << 12));

    wr(REG_RDBAL, (uint32_t)(uintptr_t)g_rx);
    wr(REG_RDBAH, 0);
    wr(REG_RDLEN, sizeof(RxDesc) * RX_DESC);
    wr(REG_RDH, 0);
    wr(REG_RDT, RX_DESC - 1);
    wr(REG_RCTL, (1u << 1) | (1u << 15) | (1u << 26));

    g_ok = 1;
    return true;
}

bool send(const void *data, uint16_t len) {
    if (!g_ok || len > BUF_SIZE) return false;
    int i = g_tx_head;
    memcpy(g_tx_buf[i], data, len);
    g_tx[i].length = len;
    g_tx[i].status = 0;
    g_tx[i].cmd = 0x0B;   // EOP | IFCS | RS
    g_tx_head = (g_tx_head + 1) % TX_DESC;
    wr(REG_TDT, (uint32_t)g_tx_head);
    for (int k = 0; k < 100000; k++) {
        if (g_tx[i].status & 0x01) return true;   // DD
    }
    return false;
}

int recv(void *buf, int max) {
    if (!g_ok) return 0;
    static int head = 0;
    RxDesc *d = &g_rx[head];
    if (!(d->status & 0x01)) return 0;            // 无包
    int len = d->length;
    if (len > max) len = max;
    memcpy(buf, g_rx_buf[head], (uint16_t)len);
    d->status = 0;
    wr(REG_RDT, (uint32_t)head);
    head = (head + 1) % RX_DESC;
    return len;
}

} // namespace e1000
