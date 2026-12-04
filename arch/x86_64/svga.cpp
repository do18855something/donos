// x86_64: VMware SVGA II 驱动 (QEMU -vga vmware / VMware 虚拟机)
// 提供 fb:: 接口, 让 gui.cpp 的桌面绘制复用。
#include "donos.h"

namespace fb {

#define SVGA_REG_ID            0
#define SVGA_REG_ENABLE        1
#define SVGA_REG_WIDTH         2
#define SVGA_REG_HEIGHT        3
#define SVGA_REG_MAX_WIDTH     4
#define SVGA_REG_MAX_HEIGHT    5
#define SVGA_REG_DEPTH         6
#define SVGA_REG_BPP           7
#define SVGA_REG_BYTES_PER_LINE 12
#define SVGA_REG_FB_START      13
#define SVGA_REG_FB_OFFSET     14
#define SVGA_REG_FB_SIZE       17
#define SVGA_REG_FIFO_START    18
#define SVGA_REG_CONFIG_DONE   20
#define SVGA_REG_SYNC          21
#define SVGA_REG_BUSY          22
#define SVGA_ID_2              0x90000002

#define SVGA_CMD_UPDATE        1

static volatile uint16_t *g_io = 0;      // BAR0 (index/value)
static volatile uint8_t  *g_fb = 0;      // BAR2 framebuffer
static volatile uint8_t  *g_fifo = 0;    // BAR1 FIFO
static int g_w = 0, g_h = 0;

static inline void svga_wr(uint32_t reg, uint32_t v) { g_io[0] = (uint16_t)reg; g_io[1] = (uint16_t)v; }
static inline uint32_t svga_rd(uint32_t reg) { g_io[0] = (uint16_t)reg; return g_io[1]; }

struct Fifo {
    uint32_t min, max, next_cmd, stop;
};

static void fifo_write(const uint32_t *words, int n) {
    Fifo *f = (Fifo *)g_fifo;
    uint32_t pos = f->next_cmd;
    for (int i = 0; i < n; i++) {
        *(volatile uint32_t *)(g_fifo + pos) = words[i];
        pos += 4;
        if (pos >= f->max) pos = f->min;
    }
    f->next_cmd = pos;
    svga_wr(SVGA_REG_SYNC, 1);
    while (svga_rd(SVGA_REG_BUSY)) { }
}

int width() { return g_w; }
int height() { return g_h; }
uint32_t *pixels() { return (uint32_t *)(uintptr_t)g_fb; }

void init(int want_w, int want_h) {
    uint8_t bus, dev, fn;
    if (!pci::find_class(0x03, 0x00, 0xFF, &bus, &dev, &fn)) return;   // VGA class
    // 更精确: 找 VMware vendor 0x15AD
    int found = 0;
    for (int b = 0; b < 256 && !found; b++)
        for (int d = 0; d < 32 && !found; d++)
            for (int f = 0; f < 8 && !found; f++) {
                if (pci::read16((uint8_t)b, (uint8_t)d, (uint8_t)f, 0) == 0x15AD) {
                    uint16_t did = pci::read16((uint8_t)b, (uint8_t)d, (uint8_t)f, 2);
                    if (did == 0x0405 || did == 0x0710) {
                        bus = (uint8_t)b; dev = (uint8_t)d; fn = (uint8_t)f;
                        found = 1;
                    }
                }
            }
    if (!found) return;

    pci::enable_device(bus, dev, fn);
    uint32_t bar0 = pci::bar(bus, dev, fn, 0);   // IO
    uint32_t bar1 = pci::bar(bus, dev, fn, 1);
    uint32_t bar2 = pci::bar(bus, dev, fn, 2);
    if (!bar0) return;

    g_io = (volatile uint16_t *)(uintptr_t)bar0;
    g_fifo = (volatile uint8_t *)(uintptr_t)bar1;   // 先按 BAR1=FIFO 试
    g_fb = (volatile uint8_t *)(uintptr_t)bar2;

    svga_wr(SVGA_REG_ID, SVGA_ID_2);
    if (svga_rd(SVGA_REG_ID) != SVGA_ID_2) return;

    uint32_t maxw = svga_rd(SVGA_REG_MAX_WIDTH);
    uint32_t maxh = svga_rd(SVGA_REG_MAX_HEIGHT);
    if (want_w > (int)maxw) want_w = (int)maxw;
    if (want_h > (int)maxh) want_h = (int)maxh;

    svga_wr(SVGA_REG_WIDTH, (uint32_t)want_w);
    svga_wr(SVGA_REG_HEIGHT, (uint32_t)want_h);
    svga_wr(SVGA_REG_BPP, 32);

    g_w = (int)svga_rd(SVGA_REG_WIDTH);
    g_h = (int)svga_rd(SVGA_REG_HEIGHT);
    // 用寄存器问设备 framebuffer 的真实物理地址 (比猜 BAR 可靠)
    uint32_t fb_addr = svga_rd(SVGA_REG_FB_START);
    uint32_t fifo_addr = svga_rd(SVGA_REG_FIFO_START);
    if (fb_addr) g_fb = (volatile uint8_t *)(uintptr_t)fb_addr;
    if (fifo_addr) g_fifo = (volatile uint8_t *)(uintptr_t)fifo_addr;
    svga_wr(SVGA_REG_ENABLE, 1);

    // FIFO: 用 BAR1 的固定区间
    Fifo *f = (Fifo *)g_fifo;
    f->min = 16;
    f->max = 16 + 0x10000;
    f->next_cmd = f->min;
    f->stop = f->min;
    svga_wr(SVGA_REG_CONFIG_DONE, 1);
    svga_wr(SVGA_REG_SYNC, 1);
    while (svga_rd(SVGA_REG_BUSY)) { }
}

// 通知设备 framebuffer 有更新
void flush(int x, int y, int w, int h) {
    if (!g_fifo || !g_fb) return;
    uint32_t cmd[5];
    cmd[0] = SVGA_CMD_UPDATE;
    cmd[1] = (uint32_t)x;
    cmd[2] = (uint32_t)y;
    cmd[3] = (uint32_t)w;
    cmd[4] = (uint32_t)h;
    fifo_write(cmd, 5);
}

} // namespace fb
