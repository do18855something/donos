// DONOS 安装器: 从 CD 系统直接安装到第一块硬盘
//   1. 写 MBR: 引导代码 + 分区表 (system 0xDA / donfs 0xDB)
//   2. 把内存里的内核镜像写到 system 分区
//   3. 在 donfs 分区上格式化 DONFS 并放几个初始文件
#include "donos.h"

extern "C" {
extern const uint8_t _binary_out_donbootloader_bin_start[];
extern const uint8_t _binary_out_hello_exe_start[];
extern const uint8_t _binary_out_hello_exe_end[];
extern const uint8_t _binary_out_gui_exe_start[];
extern const uint8_t _binary_out_gui_exe_end[];
extern const uint8_t _binary_out_donbootloader_bin_end[];
}

#ifndef KERNEL_SIZE
#define KERNEL_SIZE 65536
#endif

namespace installer {

#if !defined(__x86_64__)
void run() {}
#else

static const uint64_t SYSTEM_LBA  = 64;
static const uint64_t SYSTEM_SECS = 128;
static const uint64_t DONFS_LBA   = 192;


static int g_pct = 0;
static void progress(int pct, const char *phase) {
    g_pct = pct;
    int bar = pct / 4;                 // 25 格
    con::printf("\r[");
    for (int i = 0; i < 25; i++) con::putc(i < bar ? '#' : '-');
    con::printf("] %3d%%  %-24s", pct, phase);
    if (pct >= 100) con::putc('\n');
}

static void log_ts(const char *msg) {
    uint64_t ms = plat_millis();
    con::printf("[%5lu.%06lu] %s\n", (unsigned long)(ms / 1000), (unsigned long)((ms % 1000) * 1000), msg);
}

static void put32(uint8_t *p, uint32_t v) {
    p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); p[2] = (uint8_t)(v >> 16); p[3] = (uint8_t)(v >> 24);
}

static void mbr_entry(uint8_t *img, int slot, uint8_t type, uint32_t lba, uint32_t secs, int bootable) {
    uint8_t *e = img + 446 + slot * 16;
    memset(e, 0, 16);
    e[0] = bootable ? 0x80 : 0x00;
    e[1] = 0xFE; e[2] = 0xFF; e[3] = 0xFF;     // CHS 起始 (LBA 模式占位)
    e[4] = type;
    e[5] = 0xFE; e[6] = 0xFF; e[7] = 0xFF;
    put32(e + 8, lba);
    put32(e + 12, secs);
}

void run() {
    con::puts("\n");
    progress(4, "scanning disk");
    if (!ata::init() || !ata::present()) {
        progress(0, "no disk found");
        return;
        return;
    }
    uint64_t total = ata::sectors();
    progress(8, "disk found");

    uint64_t donfs_secs = total - DONFS_LBA;
    if (donfs_secs < 8192) {
        progress(0, "disk too small");
    return;
        return;
    }

    // ---- 1. 写 MBR ----
    static uint8_t img[512];
    memset(img, 0, 512);
    int blen = (int)(_binary_out_donbootloader_bin_end - _binary_out_donbootloader_bin_start);
    if (blen > 446) blen = 446;
    memcpy(img, _binary_out_donbootloader_bin_start, (size_t)blen);
    mbr_entry(img, 0, 0xDA, (uint32_t)SYSTEM_LBA, (uint32_t)SYSTEM_SECS, 1);
    mbr_entry(img, 1, 0xDB, (uint32_t)DONFS_LBA, (uint32_t)(donfs_secs > 0xFFFFFFFFULL ? 0xFFFFFFFFULL : donfs_secs), 0);
    img[510] = 0x55; img[511] = 0xAA;
    progress(12, "writing MBR");
    if (!ata::write(0, 1, img)) { progress(0, "MBR write failed"); return; }
    progress(20, "MBR written");

    // ---- 2. 写内核到 system 分区 ----
    // CD 启动时内核就在 0x7E00
    const uint8_t *kbase = (const uint8_t *)(uintptr_t)0x7E00;
    static uint8_t sect[512];
    uint32_t ksecs = (KERNEL_SIZE + 511) / 512;
    for (uint32_t i = 0; i < ksecs; i++) {
        memcpy(sect, kbase + i * 512, 512);
        if (!ata::write(SYSTEM_LBA + i, 1, sect)) {
            progress(0, "kernel write failed");
            return;
        }
    }
    progress(42, "kernel written");

    // ---- 3. 格式化 DONFS ----
    if (!donfs::format(DONFS_LBA, donfs_secs, "DONOS")) {
        progress(0, "DONFS format failed");
        return;
    }
    progress(72, "DONFS ready");

    donfs::write("motd.txt", "Welcome to DONOS - installed on disk, DONFS ready.");
    {
        uint32_t n1 = (uint32_t)(_binary_out_hello_exe_end - _binary_out_hello_exe_start);
        uint32_t n2 = (uint32_t)(_binary_out_gui_exe_end - _binary_out_gui_exe_start);
        donfs::write_len("hello.exe", _binary_out_hello_exe_start, n1);
        donfs::write_len("gui.exe", _binary_out_gui_exe_start, n2);
        (void)n1; (void)n2;
    }
    donfs::write("readme.txt", "DONFS supports up to 1 TiB per partition. Commands: dir / del / catch");
    progress(100, "done - reboot");
}

#endif
} // namespace installer
