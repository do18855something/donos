// DONOS x86_64 平台层: VGA 文本模式 + PS/2 键盘 + PIT + COM1
#include "donos.h"


// ---------------------------------------------------------------- 端口 I/O
static inline void outb(uint16_t p, uint8_t v) { asm volatile("outb %0, %1" ::"a"(v), "Nd"(p)); }
static inline uint8_t inb(uint16_t p) { uint8_t r; asm volatile("inb %1, %0" : "=a"(r) : "Nd"(p)); return r; }
static inline void outw(uint16_t p, uint16_t v) { asm volatile("outw %0, %1" ::"a"(v), "Nd"(p)); }
static inline void io_wait() { outb(0x80, 0); }
static inline void sti_hlt() { asm volatile("sti; hlt"); }

// ---------------------------------------------------------------- VGA 文本
static volatile uint16_t *const VGA = (volatile uint16_t *)0xB8000;
static const int VGA_COLS = 80;
static const int VGA_ROWS = 25;

// ---------------------------------------------------------------- 串口 (调试镜像)
static void serial_init() {
    outb(0x3F9, 0x00);      // 关中断
    outb(0x3FB, 0x80);      // DLAB
    outb(0x3F8, 0x01);      // 115200
    outb(0x3F9, 0x00);
    outb(0x3FB, 0x03);      // 8N1
    outb(0x3FA, 0x07);      // FIFO 打开但不丢弃已有输入
    outb(0x3FC, 0x0B);
}
static void serial_putc(char c) {
    for (int i = 0; i < 100000; i++) if (inb(0x3FD) & 0x20) break;
    outb(0x3F8, (uint8_t)c);
}

// ---------------------------------------------------------------- VGA 调色板
// BIOS / 不同固件可能把 0 号色设成灰色, 这里显式设置标准 16 色调色板,
// 保证 "纯黑背景 + 灰白文字" 的显示效果
static const uint8_t vga_pal[16][3] = {
    { 0,  0,  0}, { 0,  0, 42}, { 0, 42,  0}, { 0, 42, 42},
    {42,  0,  0}, {42,  0, 42}, {42, 21,  0}, {42, 42, 42},
    {21, 21, 21}, {21, 21, 63}, {21, 63, 21}, {21, 63, 63},
    {63, 21, 21}, {63, 21, 63}, {63, 63, 21}, {63, 63, 63},
};

static void vga_set_palette() {
    /* 先打开属性控制器的调色板地址源 (AR[0x10].bit7), 否则 DAC 写入会被忽略 */
    inb(0x3DA);
    outb(0x3C0, 0x30);
    uint8_t mode = inb(0x3C1);
    inb(0x3DA);
    outb(0x3C0, 0x30);
    outb(0x3C0, (uint8_t)(mode | 0x80));

    outb(0x3C8, 0);
    for (int i = 0; i < 16; i++) {
        outb(0x3C9, vga_pal[i][0]);
        outb(0x3C9, vga_pal[i][1]);
        outb(0x3C9, vga_pal[i][2]);
    }
}

// ---------------------------------------------------------------- PS/2 键盘
static const char keymap[128] = {
    0,   27,  '1', '2', '3', '4', '5', '6', '7', '8', '9', '0', '-', '=', '\b', '\t',
    'q', 'w', 'e', 'r', 't', 'y', 'u', 'i', 'o', 'p', '[', ']', '\n', 0,  'a', 's',
    'd', 'f', 'g', 'h', 'j', 'k', 'l', ';', '\'', '`', 0,  '\\', 'z', 'x', 'c', 'v',
    'b', 'n', 'm', ',', '.', '/', 0,   '*', 0,   ' ', 0,   0,   0,   0,   0,   0,
    0,   0,   0,   0,   0,   0,   0,   '7', '8', '9', '-', '4', '5', '6', '+', '1',
    '2', '3', '0', '.', 0,   0,   0,   0,   0,   0,   0,   0,   0,   0,   0,   0,
};
static const char keymap_shift[128] = {
    0,   27,  '!', '@', '#', '$', '%', '^', '&', '*', '(', ')', '_', '+', '\b', '\t',
    'Q', 'W', 'E', 'R', 'T', 'Y', 'U', 'I', 'O', 'P', '{', '}', '\n', 0,  'A', 'S',
    'D', 'F', 'G', 'H', 'J', 'K', 'L', ':', '"', '~', 0,  '|', 'Z', 'X', 'C', 'V',
    'B', 'N', 'M', '<', '>', '?', 0,   '*', 0,   ' ', 0,   0,   0,   0,   0,   0,
};

static int g_shift = 0;
static int g_ext = 0;      // 0xE0 前缀

static void kbd_wait_write() { for (int i = 0; i < 100000; i++) if (!(inb(0x64) & 0x02)) return; }
static void kbd_cmd(uint8_t c) { kbd_wait_write(); outb(0x60, c); }

static void kbd_init() {
    for (int i = 0; i < 64 && (inb(0x64) & 0x01); i++) (void)inb(0x60);
    outb(0x64, 0xAE);       // 启用键盘端口
    kbd_cmd(0xF4);          // 启用扫描, 会回 0xFA
    for (int i = 0; i < 1000000 && (inb(0x64) & 0x01); i++) (void)inb(0x60);
}

static int kbd_poll() {
    if (!(inb(0x64) & 0x01)) return KEY_NONE;
    uint8_t sc = inb(0x60);

    if (sc == 0xFA || sc == 0xFE || sc == 0xEE || sc == 0x00) return KEY_NONE;
    if (sc == 0xE0) { g_ext = 1; return KEY_NONE; }
    if (sc == 0xE1) return KEY_NONE;

    int released = sc & 0x80;
    uint8_t code = sc & 0x7F;

    if (code == 0x2A || code == 0x36) { g_shift = !released; g_ext = 0; return KEY_NONE; }
    if (code == 0x1D && g_ext) { g_ext = 0; return KEY_NONE; }   // Ctrl 释放/按下

    if (g_ext) {
        g_ext = 0;
        if (released) return KEY_NONE;
        switch (code) {
            case 0x48: return KEY_UP;
            case 0x50: return KEY_DOWN;
            case 0x4B: return KEY_LEFT;
            case 0x4D: return KEY_RIGHT;
            case 0x47: return KEY_HOME;
            case 0x4F: return KEY_END;
            case 0x49: return KEY_PGUP;
            case 0x51: return KEY_PGDN;
            case 0x53: return KEY_DEL;
            default: return KEY_NONE;
        }
    }

    if (released) return KEY_NONE;
    char c = g_shift ? keymap_shift[code] : keymap[code];
    return (unsigned char)c;
}

// ---------------------------------------------------------------- PIT 计时
static uint16_t pit_read_count() {
    outb(0x43, 0x00);                      // latch 通道 0
    uint8_t lo = inb(0x40);
    uint8_t hi = inb(0x40);
    return (uint16_t)(lo | ((uint16_t)hi << 8));
}

static uint16_t g_pit_last;
static uint64_t g_ns;

static void pit_init() {
    outb(0x43, 0x34);                      // 通道0, lo/hi, mode2 方波
    // 120 Hz 刷新率上限: 1193182 / 120 = 9943
    outb(0x40, 9943 & 0xFF);
    outb(0x40, (9943 >> 8) & 0xFF);
    outb(0x40, 0x00);
    outb(0x40, 0x00);                      // 除 65536
    g_pit_last = pit_read_count();
    g_ns = 0;
}

// ---------------------------------------------------------------- 串口输入 (测试/远程 shell 用)
static int g_ser_state = 0;                // 0 普通, 1 收到 ESC, 2 收到 ESC [

static int serial_feed(char c) {
    switch (g_ser_state) {
        case 0:
            if (c == 0x1B) { g_ser_state = 1; return KEY_NONE; }
            if (c == '\r') return '\n';
            if (c == 0x7F) return '\b';
            return (unsigned char)c;
        case 1:
            g_ser_state = (c == '[') ? 2 : 0;
            return KEY_NONE;
        case 2:
            g_ser_state = 0;
            switch (c) {
                case 'A': return KEY_UP;
                case 'B': return KEY_DOWN;
                case 'C': return KEY_RIGHT;
                case 'D': return KEY_LEFT;
                case 'H': return KEY_HOME;
                case 'F': return KEY_END;
                case '3': return KEY_DEL;      /* ESC [ 3 ~ */
                default: return KEY_NONE;
            }
    }
    return KEY_NONE;
}

// ---------------------------------------------------------------- 平台接口
extern "C" {

void plat_init() {
    serial_init();
    vga_set_palette();
    kbd_init();
    pit_init();
    // 纯黑屏幕: 全屏写空格, 属性 0x07 (灰白前景 / 黑背景)
    for (int i = 0; i < VGA_COLS * VGA_ROWS; i++) VGA[i] = (0x70 << 8) | ' ';
    // 硬件光标打开
    outb(0x3D4, 0x0A); outb(0x3D5, 0x0E);
    outb(0x3D4, 0x0B); outb(0x3D5, 0x0F);
    serial_putc(0x1B); serial_putc('['); serial_putc('2'); serial_putc('J');
}


// ---- UEFI GOP 帧缓冲控制台 (EFI 启动时在 0x5100 写下信息) ----
struct GopInfo { uint32_t magic; uint32_t pad; uint64_t fb; uint64_t size;
                 uint32_t w, h, stride, pad2; };
#define GOP_INFO ((volatile struct GopInfo *)0x5100)
static int  g_gop = -1;      // -1 未探测, 0 无, 1 有
static uint32_t g_gw, g_gh, g_gstride;
static volatile uint32_t *g_gfb;

#include "font8x16.h"

static void gop_probe() {
    if (g_gop >= 0) return;
    if (GOP_INFO->magic == 0x31504F47u && GOP_INFO->fb) {
        g_gfb = (volatile uint32_t *)GOP_INFO->fb;
        g_gw = GOP_INFO->w; g_gh = GOP_INFO->h; g_gstride = GOP_INFO->stride;
        g_gop = 1;
    } else {
        g_gop = 0;
    }
}

static void gop_pixel(int px, int py, uint32_t color) {
    if (px < 0 || py < 0 || (uint32_t)px >= g_gw || (uint32_t)py >= g_gh) return;
    g_gfb[(uint32_t)py * g_gstride + (uint32_t)px] = color;
}

static void gop_glyph(int cx, int cy, char ch, uint8_t attr) {
    uint32_t fg = 0x00C0C0C0, bg = 0x00000000;
    switch (attr & 0x0F) {
        case 0x0: fg = 0x00000000; break;
        case 0x1: fg = 0x000000AA; break;
        case 0x2: fg = 0x0000AA00; break;
        case 0x3: fg = 0x0000AAAA; break;
        case 0x4: fg = 0x00AA0000; break;
        case 0x5: fg = 0x00AA00AA; break;
        case 0x6: fg = 0x00AA5500; break;
        case 0x7: fg = 0x00C0C0C0; break;
        case 0x8: fg = 0x00555555; break;
        case 0x9: fg = 0x005555FF; break;
        case 0xA: fg = 0x0055FF55; break;
        case 0xB: fg = 0x0055FFFF; break;
        case 0xC: fg = 0x00FF5555; break;
        case 0xD: fg = 0x00FF55FF; break;
        case 0xE: fg = 0x00FFFF55; break;
        default:  fg = 0x00FFFFFF; break;
    }
    unsigned char c = (unsigned char)ch;
    for (int row = 0; row < 16; row++) {
        unsigned char bits = font8x16[c][row];
        for (int col = 0; col < 8; col++) {
            gop_pixel(cx * 8 + col, cy * 16 + row, (bits & (0x80 >> col)) ? fg : bg);
        }
    }
}

static void gop_fill(uint32_t color) {
    for (uint32_t y = 0; y < g_gh; y++)
        for (uint32_t x = 0; x < g_gw; x++)
            g_gfb[y * g_gstride + x] = color;
}

const char *plat_name() { return "x86_64"; }
int plat_cols() { gop_probe(); return g_gop ? (int)(g_gw / 8) : VGA_COLS; }
int plat_rows() { gop_probe(); return g_gop ? (int)(g_gh / 16) : VGA_ROWS; }

void plat_clear(uint8_t attr) {
    gop_probe();
    if (g_gop) { gop_fill((attr & 0x70) == 0x00 ? 0x00000000 : 0x00000000); return; }
    for (int i = 0; i < VGA_COLS * VGA_ROWS; i++) VGA[i] = ((uint16_t)attr << 8) | ' ';
}

void plat_cell(int x, int y, char ch, uint8_t attr) {
    gop_probe();
    if (g_gop) {
        if (x < 0 || y < 0 || x >= (int)(g_gw / 8) || y >= (int)(g_gh / 16)) return;
        gop_glyph(x, y, ch, attr);
        return;
    }
    if (x < 0 || x >= VGA_COLS || y < 0 || y >= VGA_ROWS) return;
    VGA[y * VGA_COLS + x] = ((uint16_t)attr << 8) | (uint8_t)ch;
}

void plat_flush() {}

void plat_cursor(int x, int y, int visible) {
    gop_probe();
    if (g_gop) { (void)x; (void)y; (void)visible; return; }
    if (x < 0) x = 0;
    if (x >= VGA_COLS) x = VGA_COLS - 1;
    if (y < 0) y = 0;
    if (y >= VGA_ROWS) y = VGA_ROWS - 1;
    uint16_t pos = (uint16_t)(y * VGA_COLS + x);
    outb(0x3D4, 0x0F); outb(0x3D5, (uint8_t)(pos & 0xFF));
    outb(0x3D4, 0x0E); outb(0x3D5, (uint8_t)(pos >> 8));
    if (visible) {
        outb(0x3D4, 0x0A); outb(0x3D5, 0x0E);
        outb(0x3D4, 0x0B); outb(0x3D5, 0x0F);
    } else {
        outb(0x3D4, 0x0A); outb(0x3D5, 0x20);   // bit5 = 关闭光标
    }
}

void plat_tty_putc(char c) {
    if (c == '\n') { serial_putc('\r'); serial_putc('\n'); return; }   // 串口镜像补 CR
    serial_putc(c);
}

void plat_blink(int x, int y, int visible) { plat_cursor(x, y, visible); }

int plat_is_terminal() { return 0; }

// 串口镜像: 让串口那头也能看到命令行输入
void plat_rewrite_line(int x, int y, const char *text) {
    (void)x; (void)y;
    serial_putc('\r');
    for (const char *p = text; *p; p++) serial_putc(*p);
    serial_putc(0x1B); serial_putc('['); serial_putc('K');
}

int plat_getkey() {
    int k = kbd_poll();
    if (k != KEY_NONE) return k;
    for (int i = 0; i < 8; i++) {
        if (!(inb(0x3FD) & 0x01)) break;
        int r = serial_feed((char)inb(0x3F8));
        if (r != KEY_NONE) return r;
    }
    return KEY_NONE;
}

uint64_t plat_millis() {
    uint16_t now = pit_read_count();
    uint16_t delta = (uint16_t)(g_pit_last - now);
    g_pit_last = now;
    g_ns += (uint64_t)delta * 838ULL;      // 1193182 Hz -> 838 ns
    return g_ns / 1000000ULL;
}

uint64_t plat_mem_bytes() {
    const uint32_t *mbi = (const uint32_t *)(uintptr_t)donos_boot_info;
    if (mbi && (mbi[0] & 1)) {
        uint32_t upper_kb = mbi[2];        // mem_upper: 从 1MiB 起算的 KiB
        return ((uint64_t)upper_kb + 1024ULL) * 1024ULL;
    }
    return 128ULL * 1024 * 1024;
}

void plat_sleep_ms(uint32_t ms) {
    uint64_t end = plat_millis() + ms;
    while (plat_millis() < end) io_wait();
}

void plat_reboot() {
    serial_putc('\n');
    kbd_wait_write(); outb(0x64, 0xFE);    // 键盘控制器复位
    outb(0xCF9, 0x02);
    outb(0xCF9, 0x06);                     // ACPI 重启
    for (;;) sti_hlt();
}

void plat_poweroff() {
    serial_putc('\n');
    outw(0x604, 0x2000);                   // QEMU q35 ACPI
    outw(0xB004, 0x2000);                  // 老式 piix4
    outw(0x4004, 0x3400);
    for (;;) sti_hlt();
}

} // extern "C"
