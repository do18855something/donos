// DONOS GUI 引导加载器 (文本模式 GUI 菜单)
// 启动时检测可引导设备 (硬盘 / CD-DVD), 显示菜单让用户选择, 支持 chainload 到 CD。
#include "donos.h"

namespace guiloader {

static int g_cd_present = 0;
static uint8_t g_cd_drive = 0;

static void draw_frame(int x, int y, int w, int h, const char *title) {
    con::place_cursor(x, y); con::putc('+');
    for (int i = 1; i < w - 1; i++) con::putc('-');
    con::putc('+');
    for (int r = 1; r < h - 1; r++) {
        con::place_cursor(x, y + r); con::putc('|');
        for (int i = 1; i < w - 1; i++) con::putc(' ');
        con::putc('|');
    }
    con::place_cursor(x, y + h - 1); con::putc('+');
    for (int i = 1; i < w - 1; i++) con::putc('-');
    con::putc('+');
    int tl = (int)kstrlen(title);
    if (tl > w - 4) tl = w - 4;
    con::place_cursor(x + 1 + (w - 2 - tl) / 2, y);
    for (int i = 0; i < tl; i++) con::putc(title[i]);
}

static void draw_item(int x, int y, const char *label, int selected) {
    con::place_cursor(x, y);
    con::putc(selected ? '>' : ' ');
    con::putc(' ');
    con::puts(label);
    int len = (int)kstrlen(label) + 2;
    for (int i = len; i < 46; i++) con::putc(' ');
}

#if defined(__x86_64__)
void run() {
    // ATAPI 光驱检测 (64 位下不能调 BIOS int 13h)
    g_cd_present = ata::cd_present();
    g_cd_drive = 0xE0;
    con::printf("guiloader: cd/dvd %s\n", g_cd_present ? "detected" : "not found");
    // 光驱检测失败时仍显示菜单(用户可直接选 1 进主系统)

    int w = 52, h = 10;
    int x = (con::cols() - w) / 2;
    int y = (con::rows() - h) / 2;
    if (x < 0) x = 0;
    if (y < 0) y = 0;

    const char *items[2] = { "1. DONOS  (hard disk / donfs)", "2. Boot from CD/DVD" };
    int sel = 0;
    int n = 2;

    draw_frame(x, y, w, h, "DONOS GUI Boot Loader");
    con::place_cursor(x + 2, y + 1);
    con::printf("detected: HDD%s", g_cd_present ? " + CD/DVD" : "");
    for (int i = 0; i < n; i++) draw_item(x + 2, y + 3 + i, items[i], i == sel);
    draw_item(x + 2, y + 6, "Enter=boot   Up/Down=select   Esc=skip", 0);
    con::place_cursor(x + 2, y + 3 + sel);

    for (;;) {
        int k = plat_getkey();
        if (k == KEY_NONE) { plat_sleep_ms(20); continue; }
        if (k == KEY_UP || k == KEY_DOWN) {
            sel = (sel + 1) % n;
            for (int i = 0; i < n; i++) draw_item(x + 2, y + 3 + i, items[i], i == sel);
            con::place_cursor(x + 2, y + 3 + sel);
        } else if (k == 13 || k == 0x1C) {
            break;
        } else if (k == 27) {
            sel = 0;
            break;
        }
    }

    // 清掉菜单
    for (int r = 0; r < h; r++) {
        con::place_cursor(x, y + r);
        for (int i = 0; i < w; i++) con::putc(' ');
    }
    con::place_cursor(0, con::rows() - 1);

    if (sel == 1) {
        con::printf("guiloader: rebooting to boot from CD/DVD (DL=0x%02x)...\n", g_cd_drive);
        plat_sleep_ms(200);
        plat_reboot();
    }
}

#else
// arm64: 串口终端菜单
void run() {
    con::puts("\n");
    con::puts("+--------------------------------------------------+\n");
    con::puts("|            DONOS GUI Boot Loader                  |\n");
    con::puts("+--------------------------------------------------+\n");
    con::puts("|  1. DONOS  (serial console)                       |\n");
    con::puts("|  2. Reboot                                        |\n");
    con::puts("+--------------------------------------------------+\n");
    con::puts("select [1]: ");
    int sel = 1;
    for (int i = 0; i < 3000; i++) {
        int k = plat_getkey();
        if (k == '1') { sel = 1; con::puts("1\n"); break; }
        if (k == '2') { sel = 2; con::puts("2\n"); break; }
        if (k == 13) { con::puts("\n"); break; }
        plat_sleep_ms(10);
    }
    con::puts("\n");
    if (sel == 2) { con::puts("guiloader: rebooting...\n"); plat_reboot(); }
}
#endif

int cd_present() { return g_cd_present; }
uint8_t cd_drive() { return g_cd_drive; }

} // namespace guiloader
