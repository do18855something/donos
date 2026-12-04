#include "donos.h"
#include <stdarg.h>

namespace con {

struct Cell { char ch; uint8_t attr; };

static const int MAX_COLS = 320;
static const int MAX_ROWS = 120;

static Cell   g_grid[MAX_ROWS][MAX_COLS];
static int    g_cols = 80, g_rows = 25;
static int    g_cx = 0, g_cy = 0;
static uint8_t g_attr = ATTR_DEFAULT;
static int    g_blink = 1;          // 闪烁开关
static int    g_cursor_visible = 1;
static char   g_lb[256];            // 当前行的输出缓冲 (喂给会话日志)
static int    g_lb_len = 0;

static void redraw_all() {
    for (int y = 0; y < g_rows; y++)
        for (int x = 0; x < g_cols; x++)
            plat_cell(x, y, g_grid[y][x].ch, g_grid[y][x].attr);
    plat_flush();
    plat_cursor(g_cx, g_cy, g_cursor_visible);
}

static void clear_row(int y) {
    for (int x = 0; x < g_cols; x++) { g_grid[y][x].ch = ' '; g_grid[y][x].attr = g_attr; }
    for (int x = 0; x < g_cols; x++) plat_cell(x, y, ' ', g_attr);
}

static void scroll_up() {
    memmove(&g_grid[0][0], &g_grid[1][0], (size_t)(g_rows - 1) * MAX_COLS * sizeof(Cell));
    clear_row(g_rows - 1);
    g_cy = g_rows - 1;
    if (g_rows > 0) {
        // 屏幕整体上移由平台侧决定: 有 framebuffer 的平台做整体 blit, 其余平台直接重绘
        // 为了两种平台行为一致, 这里统一做一次全屏重绘 (80x25 很小, 代价可忽略)
        redraw_all();
    }
}

void init() {
    g_cols = plat_cols();
    g_rows = plat_rows();
    if (g_cols > MAX_COLS) g_cols = MAX_COLS;
    if (g_rows > MAX_ROWS) g_rows = MAX_ROWS;
    g_cx = g_cy = 0;
    g_attr = ATTR_DEFAULT;
    plat_clear(g_attr);
    for (int y = 0; y < g_rows; y++)
        for (int x = 0; x < g_cols; x++) { g_grid[y][x].ch = ' '; g_grid[y][x].attr = g_attr; }
    plat_cursor(0, 0, 1);
}

void clear() {
    for (int y = 0; y < g_rows; y++) clear_row(y);
    plat_clear(g_attr);
    g_cx = g_cy = 0;
    plat_cursor(0, 0, g_cursor_visible);
}

void set_attr(uint8_t a) { g_attr = a; }
uint8_t attr() { return g_attr; }
int cols() { return g_cols; }
int rows() { return g_rows; }

static void put_raw(char c) {
    if (g_cx < 0) g_cx = 0;
    if (g_cx >= g_cols) { g_cx = 0; g_cy++; }
    if (g_cy >= g_rows) scroll_up();
    g_grid[g_cy][g_cx].ch = c;
    g_grid[g_cy][g_cx].attr = g_attr;
    plat_cell(g_cx, g_cy, c, g_attr);
    if (g_lb_len < (int)sizeof(g_lb) - 1) g_lb[g_lb_len++] = c;
    plat_tty_putc(c);
    g_cx++;
    if (g_cx >= g_cols) { g_cx = 0; g_cy++; if (g_cy >= g_rows) scroll_up(); }
}

static void commit_line(void) {
    g_lb[g_lb_len] = 0;
    log::add(g_lb);
    g_lb_len = 0;
    g_lb[0] = 0;
}

void putc(char c) {
    if (c == '\n') { commit_line(); plat_tty_putc('\n'); g_cx = 0; g_cy++; if (g_cy >= g_rows) scroll_up(); }
    else if (c == '\r') { g_lb_len = 0; g_lb[0] = 0; plat_tty_putc('\r'); g_cx = 0; }
    else if (c == '\b') { backspace(); return; }
    else if (c == '\t') { int n = 8 - (g_cx % 8); while (n--) put_raw(' '); }
    else put_raw(c);
    if (g_cy < g_rows) plat_cursor(g_cx, g_cy, g_cursor_visible);
}

void backspace() {
    if (g_cx > 0) {
        g_cx--;
    } else if (g_cy > 0) {
        g_cy--; g_cx = g_cols - 1;
    } else return;
    if (g_lb_len > 0) g_lb[--g_lb_len] = 0;
    g_grid[g_cy][g_cx].ch = ' ';
    g_grid[g_cy][g_cx].attr = g_attr;
    plat_cell(g_cx, g_cy, ' ', g_attr);
    plat_tty_putc('\b');
    plat_cursor(g_cx, g_cy, g_cursor_visible);
}

// 直接重画某一行: 用于命令行内编辑, 不污染会话日志
void rewrite_line(int x, int y, const char *text, int maxlen) {
    if (plat_is_terminal()) {
        plat_rewrite_line(x, y, text);
        kstrncpy(g_lb, text, sizeof(g_lb) - 1);
        g_lb_len = (int)kstrlen(g_lb);
        (void)maxlen;
        return;
    }
    if (y < 0) y = 0;
    if (y >= g_rows) y = g_rows - 1;
    if (x < 0) x = 0;
    int avail = g_cols - x;
    if (avail <= 0) return;
    int n = (int)kstrlen(text);
    if (n > avail - 1) n = avail - 1;
    int i = 0;
    for (; i < n; i++) {
        g_grid[y][x + i].ch = text[i];
        g_grid[y][x + i].attr = g_attr;
        plat_cell(x + i, y, text[i], g_attr);
    }
    for (; i < avail; i++) {
        g_grid[y][x + i].ch = ' ';
        g_grid[y][x + i].attr = g_attr;
        plat_cell(x + i, y, ' ', g_attr);
    }
    // 行缓冲同步为这一行, 继续输入时日志才正确
    kstrncpy(g_lb, text, sizeof(g_lb) - 1);
    g_lb_len = (int)kstrlen(g_lb);
    plat_rewrite_line(x, y, text);   // 镜像到串口
    (void)maxlen;
}

void puts(const char *s) { while (s && *s) putc(*s++); }

// ---------------------------------------------------------------- printf
static void out_str(const char *s) { puts(s ? s : "(null)"); }

static void out_uint(uint64_t v, int base, int width, char pad) {
    char buf[32];
    const char *digits = "0123456789abcdef";
    int i = 0;
    if (v == 0) buf[i++] = '0';
    while (v) { buf[i++] = digits[v % (unsigned)base]; v /= (unsigned)base; }
    while (i < width) buf[i++] = pad;
    while (i > 0) putc(buf[--i]);
}

static void out_int(int64_t v, int width, char pad) {
    if (v < 0) { putc('-'); out_uint((uint64_t)(-v), 10, width ? width - 1 : 0, pad); }
    else out_uint((uint64_t)v, 10, width, pad);
}

void printf(const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    for (const char *p = fmt; *p; p++) {
        if (*p != '%') { putc(*p); continue; }
        p++;
        char pad = ' ';
        int width = 0;
        int left = 0;
        if (*p == '-') { left = 1; p++; }
        if (*p == '0') { pad = '0'; p++; }
        while (*p >= '0' && *p <= '9') { width = width * 10 + (*p - '0'); p++; }
        bool is_long = false;
        if (*p == 'l') { is_long = true; p++; if (*p == 'l') p++; }
        switch (*p) {
            case 's': {
                const char *s = va_arg(ap, const char *);
                if (!s) s = "(null)";
                int len = (int)kstrlen(s);
                if (!left) for (int i = len; i < width; i++) putc(pad);
                puts(s);
                if (left) for (int i = len; i < width; i++) putc(' ');
                break;
            }
            case 'c': putc((char)va_arg(ap, int)); break;
            case 'd': case 'i':
                if (is_long) out_int(va_arg(ap, long), width, pad);
                else out_int(va_arg(ap, int), width, pad);
                break;
            case 'u':
                if (is_long) out_uint(va_arg(ap, unsigned long), 10, width, pad);
                else out_uint(va_arg(ap, unsigned), 10, width, pad);
                break;
            case 'x':
                if (is_long) out_uint(va_arg(ap, unsigned long), 16, width, pad);
                else out_uint(va_arg(ap, unsigned), 16, width, pad);
                break;
            case 'p': out_str("0x"); out_uint((uint64_t)(uintptr_t)va_arg(ap, void *), 16, 16, '0'); break;
            case '%': putc('%'); break;
            case 0: va_end(ap); return;
            default: putc('%'); putc(*p); break;
        }
    }
    va_end(ap);
}

void place_cursor(int x, int y) {
    if (x < 0) x = 0; if (x >= g_cols) x = g_cols - 1;
    if (y < 0) y = 0; if (y >= g_rows) y = g_rows - 1;
    g_cx = x; g_cy = y;
    plat_cursor(g_cx, g_cy, g_cursor_visible);
}

int cursor_x() { return g_cx; }
int cursor_y() { return g_cy; }

void set_blink(int on) {
    g_blink = on ? 1 : 0;
    g_cursor_visible = 1;
    plat_cursor(g_cx, g_cy, 1);
}

int blink_enabled() { return g_blink; }

// 光标闪烁: 500ms 翻转一次
void blink_tick() {
    static uint64_t last = 0;
    if (!g_blink) return;
    uint64_t now = plat_millis();
    if (now - last < 500) return;
    last = now;
    g_cursor_visible = !g_cursor_visible;
    plat_blink(g_cx, g_cy, g_cursor_visible);
}

} // namespace con
