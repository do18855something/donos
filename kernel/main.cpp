#include "donos.h"

// DONOS 内核入口。
// 开机: 先跑一段初始化日志 (Linux 风格 dmesg), 然后进入纯黑命令行。

extern "C" uint64_t donos_boot_info = 0;

static int g_installer_mode = 0;
static uint64_t g_donfs_lba = 0, g_donfs_secs = 0;
static uint64_t g_exfat_lba = 0, g_exfat_secs = 0;
static int g_exfat_ok = 0;
static uint64_t g_boot_lba = 0, g_boot_secs = 0;
static int g_loader_flag = 0;
static int system_donfs_ok = 0;
static int net_ok = 0;
static uint64_t g_winplus_lba = 0, g_winplus_secs = 0;
static int g_winplus_ok = 0;
static char g_services[256];
static uint64_t g_gui_lba = 0, g_gui_secs = 0;

#if defined(__x86_64__)
extern "C" {
extern const uint8_t _binary_out_hello_exe_start[];
extern const uint8_t _binary_out_hello_exe_end[];
extern const uint8_t _binary_out_gui_exe_start[];
extern const uint8_t _binary_out_gui_exe_end[];
}
#endif

static void ts() {
    uint64_t ms = plat_millis();
    con::printf("[%5lu.%06lu] ", (unsigned long)(ms / 1000),
                (unsigned long)((ms % 1000) * 1000));
}

static void show_mounts() {
#if defined(__x86_64__)
    part::Entry e[32];
    int n = part::scan(e, 32);
    if (!n) { ts(); con::puts("partition: none\n"); return; }
    ts(); con::printf("partition: %s, %d entry\n", part::gpt() ? "GPT" : "MBR", n);
    for (int i = 0; i < n; i++) {
        ts();
        con::printf("partition: %-7s LBA %-4lu %lu sectors  [%s]\n",
                    e[i].name, (unsigned long)e[i].lba, (unsigned long)e[i].sectors,
                    e[i].type == 1 ? "system" : (e[i].type == 2 ? "donfs" : "data"));
    }
#else
    ts(); con::puts("partition: (arm64 -kernel, none)\n");
#endif
}

static void boot_log() {
    con::printf("\n%s %s  %s\n", DONOS_NAME, DONOS_VERSION, plat_name());

    ts(); con::puts("boot: all-stage v3.0 (MBR+UEFI; 128 sectors / 64 KiB window, load @ 0x20000, semi-mount)\n");
    ts(); con::printf("console: %dx%d text mode, cursor blink\n", con::cols(), con::rows());
#if defined(__x86_64__)
    ts(); con::puts("memory: 0..64 GiB mapped (2 MiB pages)\n");
#else
    {
        uint64_t mb = plat_mem_bytes() / (1024 * 1024);
        ts();
        if (mb) con::printf("memory: %lu MiB\n", (unsigned long)mb);
        else con::puts("memory: physical, MMU off\n");
    }
#endif
    ts(); con::printf("cpu: %s\n", cpu::brand());
#if defined(__x86_64__)
    if (cpu::family()) {
        ts(); con::printf("cpu: %s family %u model %u stepping %u, %u logical core(s)\n",
                          cpu::vendor(), cpu::family(), cpu::model(), cpu::stepping(), cpu::logical());
        ts(); con::printf("cpu: long=%d pse=%d pae=%d nx=%d apic=%d%s%s\n",
                          cpu::has_long_mode(), cpu::has_pse(), cpu::has_pae(),
                          cpu::has_nx(), cpu::has_apic(),
                          cpu::is_intel() ? "  intel" : "",
                          cpu::is_i5() ? "  i5-skew" : "");
    }
    ts(); con::puts("timer: PIT 9943 div, 120 Hz refresh\n");
    ts(); con::puts("input: PS/2 keyboard (scan code set 1)\n");
#else
    ts(); con::puts("timer: cntpct / cntfrq\n");
    ts(); con::puts("input: PL011 uart\n");
#endif
    show_mounts();
    if (ata::present())
        { ts(); con::printf("disk: %s, %lu MiB\n", ata::driver(), (unsigned long)(ata::sectors() * 512 / (1024 * 1024))); }
    if (ata::present() && kstrstr(ata::driver(), "AHCI"))
        { ts(); con::puts("ssd: NVMe/AHCI SSD detected, DMA transfers\n"); }
    { ts(); con::printf("ddr: %lu MiB mapped (2 MiB pages, 0..64 GiB)\n", 65536UL); }
    if (donfs::mounted())
        { ts(); con::printf("donfs: %s, %lu blocks (%lu MiB), %u free, max 1 TiB/partition\n",
                            donfs::label(), (unsigned long)donfs::total_blocks(),
                            (unsigned long)donfs::total_blocks() * 4096 / (1024 * 1024),
                            donfs::free_blocks()); }
    if (g_exfat_ok)
        { ts(); con::printf("exfat: %s, %u cluster(s) (data partition)\n",
                            exfat::label(), exfat::total_blocks()); }
    if (g_gui_lba)
        { ts(); con::printf("guiloader: LBA %lu, %lu sectors (graphical boot resources)\n",
                            (unsigned long)g_gui_lba, (unsigned long)g_gui_secs); }
    if (g_winplus_ok)
        { ts(); con::printf("windowsplus: LBA %lu, %lu sectors (Windows EXE compatibility)\n",
                            (unsigned long)g_winplus_lba, (unsigned long)g_winplus_secs); }
    if (g_boot_lba)
        { ts(); con::printf("boot: services: %s\n", g_services[0] ? g_services : "(none)"); }
#if defined(__x86_64__)
    if (usb::ehci_count() || usb::xhci_count()) {
        ts(); con::printf("usb: EHCI(2.0) x%d  XHCI(3.0) x%d", usb::ehci_count(), usb::xhci_count());
        if (usb::xhci_ports()) con::printf("  %d port(s)", usb::xhci_ports());
        con::printf("  cmdring=%s", xhci::ok() ? "ok" : "fail");
        con::putc('\n');
    }
#endif
#if defined(__x86_64__)
    if (net_ok) {
        char m[18];
        const uint8_t *mac = e1000::mac();
        const char *hex = "0123456789abcdef";
        for (int i = 0; i < 6; i++) {
            m[i*3] = hex[mac[i] >> 4];
            m[i*3+1] = hex[mac[i] & 0xF];
            m[i*3+2] = (i < 5) ? ':' : 0;
        }
        ts(); con::printf("net: e1000 (Intel 82540EM) mac %s\n", m);
        if (net_ok == 2) {
            uint32_t ip = net::my_ip(), gw = net::gateway(), dns = net::dns();
            ts(); con::printf("net: ip %u.%u.%u.%u  gw %u.%u.%u.%u  dns %u.%u.%u.%u (dhcp)\n",
                              ip & 0xFF, (ip >> 8) & 0xFF, (ip >> 16) & 0xFF, (ip >> 24) & 0xFF,
                              gw & 0xFF, (gw >> 8) & 0xFF, (gw >> 16) & 0xFF, (gw >> 24) & 0xFF,
                              dns & 0xFF, (dns >> 8) & 0xFF, (dns >> 16) & 0xFF, (dns >> 24) & 0xFF);
        }
    }
#endif
#if defined(__x86_64__)
    {
        part::Entry be[32];
        int bn = part::scan(be, 32);
        uint64_t blba = 0, glba = 0, gsec = 0, llba = 0;
        for (int i = 0; i < bn; i++) {
            if (be[i].type == 6) blba = be[i].lba;
            if (be[i].type == 5) { glba = be[i].lba; gsec = be[i].sectors; }
            if (be[i].type == 11) llba = be[i].lba;
        }
        boot_mech::run(be, bn, blba, glba, gsec, llba);
        {
            uint64_t cache_lba = 0;
            const char *svc = g_services;
            for (int i = 0; i < bn; i++) if (be[i].type == 13) cache_lba = be[i].lba;
            boot_mech2::run(be, bn, cache_lba, svc);
            const boot_mech2::Result &r2 = boot_mech2::result();
            ts(); con::printf("boot: fp=%d gen=%lu svc=%d\n",
                              r2.fp_ok, (unsigned long)r2.gen, r2.services);
        }
        const boot_mech::Report &r = boot_mech::report();
        ts(); con::printf("boot: crc=%s a20=%d boot#%lu safe=%d parts=%d/%d kernels=%d cfg=\"%s\"\n",
                          r.crc_ok ? "ok" : "?", r.a20, (unsigned long)r.boot_count,
                          r.safe_mode, r.healthy_parts, r.part_total, r.kernels, r.cfg);
    }
#endif
    if (system_donfs_ok)
        { ts(); con::printf("sysfs: DONFS on system partition, %lu blocks (system files)\n",
                            (unsigned long)donfs::total_blocks()); }
    ts(); con::printf("ramfs: %d file(s)\n", fs::count());
    ts(); con::puts("shell: ready\n");
}

static void init_storage() {
    ata::init();
    // 挂 DONFS 分区 (0xDB / GPT DONFS GUID); AHCI 首次读取偶发超时, 重试几次
    int found = 0;
    for (int i = 0; i < 4 && !found; i++) {
        if (i) { ata::init(); plat_sleep_ms(30); }
        found = part::find_first(2, &g_donfs_lba, &g_donfs_secs);
    }
    if (found) {
        if (!donfs::mount(g_donfs_lba, g_donfs_secs)) {
            if (donfs::format(g_donfs_lba, g_donfs_secs, "DONOS")) {
                donfs::write("motd.txt", "Welcome to DONOS - DONFS is ready.");
                donfs::write("readme.txt", "DONFS up to 1 TiB. commands: dir del catch install format run");
#if defined(__x86_64__)
                donfs::write_len("hello.exe", _binary_out_hello_exe_start,
                                 (uint32_t)(_binary_out_hello_exe_end - _binary_out_hello_exe_start));
                donfs::write_len("gui.exe", _binary_out_gui_exe_start,
                                 (uint32_t)(_binary_out_gui_exe_end - _binary_out_gui_exe_start));
#endif
            }
        }
    } else {
        // 没有 donfs 分区 -> 这是安装介质, 进安装模式
        g_installer_mode = 1;
    }
#if defined(__x86_64__)
    usb::init();
    xhci::init();
#endif
#if defined(__x86_64__)
    registry::init();
    // 网卡 + DHCP
    if (e1000::init()) net_ok = net::init() ? 2 : 1;
#endif
    // system 分区上的 DONFS (超级块在块 16, 前 16 块是内核)
    {
        static uint64_t sys_lba = 0, sys_secs = 0;
        if (part::find_first(1, &sys_lba, &sys_secs)) {
            system_donfs_ok = donfs::mount_at(sys_lba, sys_secs, 16) ? 1 : 0;
        }
    }
    // exFAT 数据分区 (type 0x07)
    if (part::find_first(4, &g_exfat_lba, &g_exfat_secs)) {
        g_exfat_ok = exfat::mount(g_exfat_lba, g_exfat_secs) ? 1 : 0;
    }
#if defined(__x86_64__)
    // BIOS 的 warm-boot 标志: reboot 后 0x472 会被写成 0x1234
    {
        uint16_t warm = *(volatile uint16_t *)0x472;
        if (warm == 0x1234) g_loader_flag = 1;
    }
#endif
    // 上次执行过 loader 命令? (GUI 引导菜单请求)
    if (donfs::mounted() && donfs::size("loader.flag") >= 0) {
        g_loader_flag = 1;
        donfs::remove("loader.flag");
    }
    // running.flag: 上次运行结束时留下的"系统跑过"标记
    // -> 说明这次是重启(硬重启也算), 弹 GUI 菜单; 首次开机没有这个标记
    if (donfs::mounted() && donfs::size("running.flag") >= 0) {
        g_loader_flag = 1;
        donfs::remove("running.flag");
    }
    // windowsplus 分区: Windows EXE 兼容区
    if (part::find_first(14, &g_winplus_lba, &g_winplus_secs)) g_winplus_ok = 1;
    // guiloader 分区 (图形引导加载器资源) 和 boot 分区 (服务清单)
    part::find_first(5, &g_gui_lba, &g_gui_secs);
    if (part::find_first(6, &g_boot_lba, &g_boot_secs)) {
        static uint8_t svc[512];
        if (ata::read(g_boot_lba, 1, svc)) {
            int n = 0;
            for (int i = 0; i < 255 && svc[i] && svc[i] != '\n' && svc[i] != '\r'; i++)
                g_services[n++] = (char)svc[i];
            g_services[n] = 0;
        }
    }
}

extern "C" void kmain(uint64_t boot_magic, uint64_t boot_info) {
    (void)boot_magic;
    donos_boot_info = boot_info;

    plat_init();      // 架构层: 显示 / 键盘 / 定时器 / 串口
    cpu::init();      // CPUID 识别与特性检测
    con::init();      // 字符网格初始化 (纯黑)
    log::init();
    init_storage();
    shell::init();

    boot_log();       // 开机日志 (类似 Linux dmesg)
#if defined(__aarch64__)
    fb::init(1024, 768);   // ramfb: 让 QEMU 把这块内存当屏幕
    // gui::boot();  (图形层已移除)
    // gui::draw_desktop();
#elif defined(__x86_64__)
    fb::init(1024, 768);   // VMware SVGA (或 QEMU -vga vmware)
    if (fb::width()) {
        // gui::boot();
        // gui::draw_desktop();
        fb::flush(0, 0, fb::width(), fb::height());
    }
#endif
    // GUI 引导选择器已移除 (all-stage v0.2)
    if (donfs::mounted()) donfs::write("running.flag", "1");   // 标记系统运行过

    if (g_installer_mode) {
        installer::run();
    }

    shell::prompt();  // 输出 "donos> ", 光标交给闪烁逻辑

    for (;;) {
        int k = plat_getkey();
        if (k != KEY_NONE) shell::feed(k);
        con::blink_tick();          // 500ms 翻转一次光标
    }
}
