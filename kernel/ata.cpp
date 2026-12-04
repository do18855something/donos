// DONOS ATA PIO 磁盘驱动 (主/从 IDE, 28-bit LBA)
#include "donos.h"

namespace ata_ide {

#if !defined(__x86_64__)
bool init() { return false; }
bool present() { return false; }
uint64_t sectors() { return 0; }
bool read(uint64_t, uint8_t, void *) { return false; }
bool write(uint64_t, uint8_t, const void *) { return false; }

#else

static const uint16_t IO    = 0x1F0;
static const uint16_t CTRL  = 0x3F6;

static inline void outb(uint16_t p, uint8_t v) { asm volatile("outb %0, %1" ::"a"(v), "Nd"(p)); }
static inline uint8_t inb(uint16_t p) { uint8_t r; asm volatile("inb %1, %0" : "=a"(r) : "Nd"(p)); return r; }
static inline uint16_t inw(uint16_t p) { uint16_t r; asm volatile("inw %1, %0" : "=a"(r) : "Nd"(p)); return r; }
static inline void outw(uint16_t p, uint16_t v) { asm volatile("outw %0, %1" ::"a"(v), "Nd"(p)); }

#define ATA_REG_DATA      (IO + 0)
#define ATA_REG_ERROR     (IO + 1)
#define ATA_REG_SECCOUNT  (IO + 2)
#define ATA_REG_LBA0      (IO + 3)
#define ATA_REG_LBA1      (IO + 4)
#define ATA_REG_LBA2      (IO + 5)
#define ATA_REG_DRIVE     (IO + 6)
#define ATA_REG_STATUS    (IO + 7)
#define ATA_REG_CMD       (IO + 7)
#define ATA_REG_CTRL      (CTRL + 0)

static int      g_present = 1;
static uint64_t g_sectors = 0;

static void delay400() {
    for (int i = 0; i < 4; i++) (void)inb(ATA_REG_STATUS);
}

static int wait_ready(int want_drq) {
    for (int i = 0; i < 1000000; i++) {
        uint8_t st = inb(ATA_REG_STATUS);
        if (st & 0x80) continue;          // BSY
        if (st & 0x01) return 0;          // ERR
        if (!want_drq || (st & 0x08)) return 1;
    }
    return 0;
}

static void select_lba(uint64_t lba, uint8_t count) {
    outb(ATA_REG_DRIVE, (uint8_t)(0xE0 | ((lba >> 24) & 0x0F)));
    delay400();
    outb(ATA_REG_SECCOUNT, count);
    outb(ATA_REG_LBA0, (uint8_t)(lba & 0xFF));
    outb(ATA_REG_LBA1, (uint8_t)((lba >> 8) & 0xFF));
    outb(ATA_REG_LBA2, (uint8_t)((lba >> 16) & 0xFF));
}

bool init() {
    outb(ATA_REG_CTRL, 0);                // 关中断
    outb(ATA_REG_DRIVE, 0xA0);            // 主盘
    delay400();
    if (!wait_ready(0)) return false;

    // IDENTIFY
    outb(ATA_REG_SECCOUNT, 0);
    outb(ATA_REG_LBA0, 0);
    outb(ATA_REG_LBA1, 0);
    outb(ATA_REG_LBA2, 0);
    outb(ATA_REG_CMD, 0xEC);
    delay400();
    uint8_t st = inb(ATA_REG_STATUS);
    if (st == 0) return false;            // 没有设备
    if (!wait_ready(0)) return false;

    uint16_t id[256];
    for (int i = 0; i < 256; i++) id[i] = inw(ATA_REG_DATA);

    uint32_t lba28 = ((uint32_t)id[61] << 16) | id[60];
    // LBA48 支持时取 64 位容量
    uint64_t lba48 = ((uint64_t)id[103] << 48) | ((uint64_t)id[102] << 32) |
                     ((uint64_t)id[101] << 16) | id[100];
    g_sectors = lba48 ? lba48 : lba28;
    g_present = 1;
    return true;
}

bool present() { return g_present; }
uint64_t sectors() { return g_sectors; }

bool read(uint64_t lba, uint8_t count, void *buf) {
    if (!g_present || !count) return false;
    wait_ready(0);
    select_lba(lba, count);
    outb(ATA_REG_CMD, 0x20);              // READ SECTORS
    uint16_t *p = (uint16_t *)buf;
    for (int s = 0; s < count; s++) {
        if (!wait_ready(1)) return false;
        for (int i = 0; i < 256; i++) p[i] = inw(ATA_REG_DATA);
        p += 256;
        delay400();
    }
    return true;
}

bool write(uint64_t lba, uint8_t count, const void *buf) {
    if (!g_present || !count) return false;
    wait_ready(0);
    select_lba(lba, count);
    outb(ATA_REG_CMD, 0x30);              // WRITE SECTORS
    const uint16_t *p = (const uint16_t *)buf;
    for (int s = 0; s < count; s++) {
        if (!wait_ready(1)) return false;
        for (int i = 0; i < 256; i++) outw(ATA_REG_DATA, p[i]);
        p += 256;
        delay400();
    }
    // flush
    outb(ATA_REG_CMD, 0xE7);
    wait_ready(0);
    return true;
}

#endif

#if defined(__x86_64__)
// 检测 IDE 通道上的 ATAPI 光驱 (IDENTIFY word0 低字节 = 0x85)
static int probe_atapi(uint16_t io, uint8_t drive) {
    uint16_t id[256];
    outb(io + 6, drive);
    outb(io + 2, 0); outb(io + 3, 0); outb(io + 4, 0);
    outb(io + 7, 0xA0);                 // IDENTIFY (ATAPI 接受)
    inb(io + 7);
    if (!wait_ready(0)) return 0;
    inb(io + 7);
    for (int i = 0; i < 256; i++) id[i] = inw(io);
    return (id[0] & 0xFF) == 0x85;      // ATAPI
}

int cd_present() {
    if (probe_atapi(0x1F0, 0xB0)) return 1;   // secondary
    if (probe_atapi(0x170, 0xA0)) return 1;   // second channel primary
    if (probe_atapi(0x170, 0xB0)) return 1;
    return 0;
}
#else
int cd_present() { return 0; }
#endif
} // namespace ata_ide
