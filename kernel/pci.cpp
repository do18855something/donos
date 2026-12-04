#include "donos.h"

// DONOS PCI 枚举 (0xCF8/0xCFC)
#include "donos.h"

#if defined(__x86_64__)
namespace pci {

static inline void outl(uint16_t p, uint32_t v) { asm volatile("outl %0, %1" ::"a"(v), "Nd"(p)); }
static inline uint32_t inl(uint16_t p) { uint32_t r; asm volatile("inl %1, %0" : "=a"(r) : "Nd"(p)); return r; }

static uint32_t addr(uint8_t bus, uint8_t dev, uint8_t fn, uint8_t off) {
    return 0x80000000u | ((uint32_t)bus << 16) | ((uint32_t)dev << 11) |
           ((uint32_t)fn << 8) | (off & 0xFC);
}

uint32_t read32(uint8_t bus, uint8_t dev, uint8_t fn, uint8_t off) {
    outl(0xCF8, addr(bus, dev, fn, off));
    return inl(0xCFC);
}

uint16_t read16(uint8_t bus, uint8_t dev, uint8_t fn, uint8_t off) {
    uint32_t v = read32(bus, dev, fn, off & 0xFC);
    return (uint16_t)((v >> ((off & 2) * 8)) & 0xFFFF);
}

uint8_t read8(uint8_t bus, uint8_t dev, uint8_t fn, uint8_t off) {
    uint32_t v = read32(bus, dev, fn, off & 0xFC);
    return (uint8_t)((v >> ((off & 3) * 8)) & 0xFF);
}

void write32(uint8_t bus, uint8_t dev, uint8_t fn, uint8_t off, uint32_t v) {
    outl(0xCF8, addr(bus, dev, fn, off));
    outl(0xCFC, v);
}

int find_class(uint8_t base_class, uint8_t subclass, uint8_t prog_if, uint8_t *bus_out,
               uint8_t *dev_out, uint8_t *fn_out) {
    for (int bus = 0; bus < 256; bus++) {
        for (int dev = 0; dev < 32; dev++) {
            for (int fn = 0; fn < 8; fn++) {
                uint16_t vendor = read16((uint8_t)bus, (uint8_t)dev, (uint8_t)fn, 0);
                if (vendor == 0xFFFF) continue;
                uint8_t cls = read8((uint8_t)bus, (uint8_t)dev, (uint8_t)fn, 0x0B);
                uint8_t sub = read8((uint8_t)bus, (uint8_t)dev, (uint8_t)fn, 0x0A);
                uint8_t pi = read8((uint8_t)bus, (uint8_t)dev, (uint8_t)fn, 0x09);
                if (cls == base_class && sub == subclass && (prog_if == 0xFF || pi == prog_if)) {
                    if (bus_out) *bus_out = (uint8_t)bus;
                    if (dev_out) *dev_out = (uint8_t)dev;
                    if (fn_out) *fn_out = (uint8_t)fn;
                    return 1;
                }
            }
        }
    }
    return 0;
}

// 打开内存空间 + bus master
void enable_device(uint8_t bus, uint8_t dev, uint8_t fn) {
    uint32_t cmd = read32(bus, dev, fn, 0x04);
    cmd |= 0x0006;                       // MEM | BUS MASTER
    write32(bus, dev, fn, 0x04, cmd);
}

uint32_t bar(uint8_t bus, uint8_t dev, uint8_t fn, int idx) {
    uint32_t v = read32(bus, dev, fn, (uint8_t)(0x10 + idx * 4));
    if (v & 1) return 0;                 // IO BAR
    return v & 0xFFFFFFF0u;
}

} // namespace pci

#else
namespace pci {
uint32_t read32(uint8_t, uint8_t, uint8_t, uint8_t) { return 0xFFFFFFFF; }
uint16_t read16(uint8_t, uint8_t, uint8_t, uint8_t) { return 0xFFFF; }
uint8_t  read8(uint8_t, uint8_t, uint8_t, uint8_t) { return 0xFF; }
void     write32(uint8_t, uint8_t, uint8_t, uint8_t, uint32_t) {}
int      find_class(uint8_t, uint8_t, uint8_t, uint8_t *, uint8_t *, uint8_t *) { return 0; }
void     enable_device(uint8_t, uint8_t, uint8_t) {}
uint32_t bar(uint8_t, uint8_t, uint8_t, int) { return 0; }
}
#endif
