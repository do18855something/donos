// DONOS 块设备抽象: IDE(ATA PIO) -> SATA/AHCI -> NVMe 依次探测
#include "donos.h"

namespace ata_ide {
bool     init();
uint64_t sectors();
bool     read(uint64_t lba, uint8_t count, void *buf);
bool     write(uint64_t lba, uint8_t count, const void *buf);
void     release();
int      cd_present();
}

namespace ata {

static int g_drv = 0;         // 1=IDE 2=AHCI 3=NVMe
static int g_sectors = 0;
static const char *g_name = "none";

bool init() {
    g_drv = 0;
    if (ata_ide::init()) {
        g_drv = 1; g_sectors = (int)(ata_ide::sectors() > 0x7FFFFFFF ? 0x7FFFFFFF : ata_ide::sectors());
        g_name = "ATA (IDE)";
        return true;
    }
#if defined(__x86_64__)
    if (ahci::init()) {
        uint64_t s = ahci::sectors();
        g_drv = 2;
        g_sectors = s > 0x7FFFFFFF ? 0x7FFFFFFF : (int)s;
        g_name = "AHCI (SATA/M.2)";
        return true;
    }
    if (nvme::init()) {
        uint64_t s = nvme::sectors();
        g_drv = 3;
        g_sectors = s > 0x7FFFFFFF ? 0x7FFFFFFF : (int)s;
        g_name = "NVMe (M.2)";
        return true;
    }
#endif
    return false;
}

bool present() { return g_drv != 0; }
bool cd_present() { return ata_ide::cd_present(); }
uint64_t sectors() { return (uint64_t)g_sectors; }
const char *driver() { return g_name; }

bool read(uint64_t lba, uint8_t count, void *buf) {
    if (g_drv == 1) return ata_ide::read(lba, count, buf);
    if (g_drv == 2) return ahci::read(lba, count, buf);
    if (g_drv == 3) return nvme::read(lba, count, buf);
    return false;
}

bool write(uint64_t lba, uint8_t count, const void *buf) {
    if (g_drv == 1) return ata_ide::write(lba, count, buf);
    if (g_drv == 2) return ahci::write(lba, count, buf);
    if (g_drv == 3) return nvme::write(lba, count, buf);
    return false;
}

} // namespace ata
