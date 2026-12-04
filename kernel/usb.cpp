// DONOS USB 控制器探测: EHCI (USB 2.0) / XHCI (USB 3.0)
// 目前做到 PCI 枚举 + 控制器识别 + XHCI 端口状态读取;
// 完整的设备枚举/传输 (TRB 环) 是后续工作。
#include "donos.h"

namespace usb {

static int g_ehci = 0, g_xhci = 0;
static int g_xhci_ports = 0;
static uint32_t g_xhci_mmio = 0;

#define XHCI_CAPLENGTH 0x00
#define XHCI_HCSPARAMS1 0x04
#define XHCI_USBCMD 0x00
#define XHCI_USBSTS 0x04
#define XHCI_PORTSC 0x400

static inline uint32_t rd32(uintptr_t base, uint32_t off) {
    return *(volatile uint32_t *)(base + off);
}
static inline uint8_t rd8(uintptr_t base, uint32_t off) {
    return *(volatile uint8_t *)(base + off);
}

bool init() {
    g_ehci = g_xhci = 0;
    for (int b = 0; b < 256; b++)
        for (int d = 0; d < 32; d++)
            for (int f = 0; f < 8; f++) {
                uint16_t vendor = pci::read16((uint8_t)b, (uint8_t)d, (uint8_t)f, 0);
                if (vendor == 0xFFFF) continue;
                uint8_t cls = pci::read8((uint8_t)b, (uint8_t)d, (uint8_t)f, 0x0B);
                uint8_t sub = pci::read8((uint8_t)b, (uint8_t)d, (uint8_t)f, 0x0A);
                uint8_t pi  = pci::read8((uint8_t)b, (uint8_t)d, (uint8_t)f, 0x09);
                if (cls != 0x0C || sub != 0x03) continue;   // 串行总线 / USB

                if (pi == 0x20) {                            // EHCI (USB 2.0)
                    g_ehci++;
                } else if (pi == 0x30) {                     // XHCI (USB 3.0)
                    g_xhci++;
                    pci::enable_device((uint8_t)b, (uint8_t)d, (uint8_t)f);
                    uint32_t bar0 = pci::bar((uint8_t)b, (uint8_t)d, (uint8_t)f, 0);
                    if (bar0 && !g_xhci_mmio) {
                        g_xhci_mmio = bar0;
                        uint8_t caplen = rd8(bar0, XHCI_CAPLENGTH);
                        uint32_t hcs1 = rd32(bar0, XHCI_HCSPARAMS1);
                        g_xhci_ports = (int)((hcs1 >> 24) & 0xFF);
                        (void)caplen;
                    }
                }
            }
    return g_ehci || g_xhci;
}

int ehci_count() { return g_ehci; }
int xhci_count() { return g_xhci; }
int xhci_ports() { return g_xhci_ports; }
uint32_t xhci_mmio() { return g_xhci_mmio; }

// 读 XHCI 端口连接状态 (bit0 = CCS)
int xhci_port_connected(int port) {
    if (!g_xhci_mmio || port < 1 || port > g_xhci_ports) return -1;
    uint32_t portsc = rd32(g_xhci_mmio, XHCI_PORTSC + (uint32_t)(port - 1) * 0x10);
    return (portsc & 1) ? (int)((portsc >> 10) & 0xF) : 0;   // 返回 speed id
}

} // namespace usb
