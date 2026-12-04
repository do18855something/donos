// DONOS Windows 兼容层: 窗口管理 + 消息队列 + GDI 子集 (画在 VGA 13h)
#include "donos.h"

namespace wingui {

struct Win {
    int id;
    int x, y, w, h;
    char title[48];
    int visible;
    uint8_t bg;
    uint8_t fg;
};
static Win g_win[8];
static int g_win_count = 0;
static int g_next_id = 1;
static int g_active = 0;

struct Msg { int hwnd, msg, wparam, lparam; };
static Msg g_q[32];
static int g_q_head = 0, g_q_tail = 0;

static void q_push(int hwnd, int msg, int wp, int lp) {
    int next = (g_q_tail + 1) % 32;
    if (next == g_q_head) return;
    g_q[g_q_tail].hwnd = hwnd;
    g_q[g_q_tail].msg = msg;
    g_q[g_q_tail].wparam = wp;
    g_q[g_q_tail].lparam = lp;
    g_q_tail = next;
}

int create(int x, int y, int w, int h, const char *title) {
    if (g_win_count >= 8) return 0;
    Win *p = &g_win[g_win_count++];
    p->id = g_next_id++;
    p->x = x; p->y = y; p->w = w; p->h = h;
    p->visible = 0;
    p->bg = (uint8_t)(0x20 + g_win_count * 0x10);
    p->fg = 255;
    kstrncpy(p->title, title ? title : "Window", 47);
    return p->id;
}

Win *find(int id) {
    for (int i = 0; i < g_win_count; i++) if (g_win[i].id == id) return &g_win[i];
    return 0;
}

void show(int id, int visible) {
    Win *p = find(id);
    if (!p) return;
    p->visible = visible;
    p->bg = visible ? p->bg : 0;
    q_push(id, 0x000F, visible ? 1 : 0, 0);   // WM_PAINT
}

void invalidate(int id) {
    Win *p = find(id);
    if (p) q_push(id, 0x000F, 0, 0);
}

// 8x8 字体 (只画大写与数字, 复用 win10 的简化版)
static const uint8_t F8[40][8] = {
{0x3E,0x63,0x63,0x7F,0x63,0x63,0x63,0},{0x3F,0x66,0x66,0x3E,0x66,0x66,0x3F,0},
{0x3C,0x66,0x03,0x03,0x03,0x66,0x3C,0},{0x1F,0x36,0x66,0x66,0x66,0x36,0x1F,0},
{0x7F,0x46,0x16,0x1E,0x16,0x46,0x7F,0},{0x7F,0x46,0x16,0x1E,0x16,0x06,0x0F,0},
{0x3C,0x66,0x03,0x73,0x63,0x66,0x7C,0},{0x33,0x33,0x33,0x3F,0x33,0x33,0x33,0},
{0x1E,0x0C,0x0C,0x0C,0x0C,0x0C,0x1E,0},{0x78,0x30,0x30,0x30,0x33,0x33,0x1E,0},
{0x67,0x66,0x36,0x1E,0x36,0x66,0x67,0},{0x0F,0x06,0x06,0x06,0x46,0x66,0x7F,0},
{0x63,0x77,0x7F,0x7F,0x6B,0x63,0x63,0},{0x63,0x67,0x6F,0x7B,0x73,0x63,0x63,0},
{0x1C,0x36,0x63,0x63,0x63,0x36,0x1C,0},{0x3F,0x66,0x66,0x3E,0x06,0x06,0x0F,0},
{0x1E,0x33,0x33,0x33,0x3B,0x1E,0x38,0},{0x3F,0x66,0x66,0x3E,0x36,0x66,0x67,0},
{0x1E,0x33,0x07,0x0E,0x38,0x33,0x1E,0},{0x3F,0x2D,0x0C,0x0C,0x0C,0x0C,0x1E,0},
{0x33,0x33,0x33,0x33,0x33,0x33,0x3F,0},{0x33,0x33,0x33,0x33,0x33,0x1E,0x0C,0},
{0x63,0x63,0x6B,0x7F,0x7F,0x77,0x63,0},{0x63,0x63,0x36,0x1C,0x36,0x63,0x63,0},
{0x33,0x33,0x33,0x1E,0x0C,0x0C,0x1E,0},{0x7F,0x63,0x31,0x18,0x4C,0x66,0x7F,0},
{0x3E,0x63,0x6F,0x7B,0x73,0x63,0x3E,0},{0x0C,0x1E,0x0C,0x0C,0x0C,0x0C,0x3F,0},
{0x1E,0x33,0x30,0x1C,0x06,0x33,0x3F,0},{0x1E,0x33,0x30,0x1C,0x30,0x33,0x1E,0},
{0x38,0x3C,0x36,0x33,0x7F,0x30,0x78,0},{0x3F,0x03,0x1F,0x30,0x30,0x33,0x1E,0},
{0x1C,0x06,0x03,0x1F,0x33,0x33,0x1E,0},{0x3F,0x33,0x30,0x18,0x0C,0x0C,0x0C,0},
{0x1E,0x33,0x33,0x1E,0x33,0x33,0x1E,0},{0x1E,0x33,0x33,0x3E,0x30,0x18,0x0E,0},
{0x00,0x0C,0x0C,0x00,0x00,0x0C,0x0C,0},{0x00,0x00,0x00,0x3F,0x00,0x00,0x00,0},
{0x3E,0x63,0x63,0x63,0x63,0x63,0x3E,0},{0x00,0x00,0x00,0x00,0x00,0x00,0x00,0}
};

static void put_char(int x, int y, char c, uint8_t fg, uint8_t bg) {
    if (c >= 'a' && c <= 'z') c = (char)(c - 32);
    int idx = (c >= 'A' && c <= 'Z') ? (c - 'A') : (c == '0' ? 38 : (c >= '0' && c <= '9' ? 0 : 36));
    if (c == '.') idx = 35;
    if (c == ' ') idx = 39;
    if (idx < 0 || idx > 39) idx = 39;
    const uint8_t *g = F8[idx];
    for (int r = 0; r < 8; r++)
        for (int b = 0; b < 8; b++)
            vga13::put(x + b, y + r, (g[r] & (1 << b)) ? fg : bg);
}

void draw_all() {
    vga13::clear(0x08);
    // 任务栏
    vga13::rect_fill(0, 190, 320, 10, 0x18);
    for (int i = 0; i < g_win_count; i++) {
        Win *p = &g_win[i];
        if (!p->visible) continue;
        vga13::rect_fill(p->x, p->y, p->w, p->h, p->bg);
        vga13::rect_fill(p->x, p->y, p->w, 10, 0x10);
        int tx = p->x + 3;
        for (const char *s = p->title; *s && tx < p->x + p->w - 12; s++, tx += 8)
            put_char(tx, p->y + 1, *s, 255, 0x10);
        vga13::rect_fill(p->x + p->w - 10, p->y + 1, 8, 8, 0xC0);
        vga13::line(p->x, p->y, p->x + p->w - 1, p->y, 0x40);
        vga13::line(p->x, p->y + p->h - 1, p->x + p->w - 1, p->y + p->h - 1, 0x40);
    }
}

void text(int x, int y, const char *s, uint8_t fg, uint8_t bg) {
    for (; *s; s++, x += 8) put_char(x, y, *s, fg, bg);
}

int get_msg(int *hwnd, int *msg, int *wp, int *lp, int timeout_ms) {
    for (int t = 0; t < timeout_ms / 10; t++) {
        if (g_q_head != g_q_tail) {
            *hwnd = g_q[g_q_head].hwnd;
            *msg = g_q[g_q_head].msg;
            *wp = g_q[g_q_head].wparam;
            *lp = g_q[g_q_head].lparam;
            g_q_head = (g_q_head + 1) % 32;
            return 1;
        }
        plat_sleep_ms(10);
    }
    return 0;
}

void post_quit(int code) { q_push(0, 0x0012, code, 0); }   // WM_QUIT
int active() { return g_active; }
void set_active(int on) { g_active = on; }

} // namespace wingui

// ---- user32 exports ----
extern "C" __attribute__((ms_abi)) void *CreateWindowExA(unsigned ex, const char *cls, const char *title,
                                                         unsigned style, int x, int y, int w, int h,
                                                         void *parent, void *menu, void *inst, void *param) {
    (void)ex; (void)cls; (void)style; (void)parent; (void)menu; (void)inst; (void)param;
    int id = wingui::create(x, y, w, h, title);
    return (void *)(uintptr_t)id;
}

extern "C" __attribute__((ms_abi)) int ShowWindow(void *hwnd, int cmd) {
    wingui::show((int)(uintptr_t)hwnd, cmd != 0);
    return 1;
}

extern "C" __attribute__((ms_abi)) int UpdateWindow(void *hwnd) {
    wingui::invalidate((int)(uintptr_t)hwnd);
    wingui::draw_all();
    return 1;
}

extern "C" __attribute__((ms_abi)) int GetMessageA(void *msg, void *hwnd, unsigned min, unsigned max) {
    (void)hwnd; (void)min; (void)max;
    int h = 0, m = 0, w = 0, l = 0;
    if (!wingui::get_msg(&h, &m, &w, &l, 1000)) { ((int *)msg)[0] = 0; return 0; }
    ((int *)msg)[0] = h;   // hwnd
    ((int *)msg)[1] = m;   // msg
    ((int *)msg)[2] = w;
    ((int *)msg)[3] = l;
    return 1;
}

extern "C" __attribute__((ms_abi)) int DispatchMessageA(void *msg) {
    (void)msg;
    return 0;
}

extern "C" __attribute__((ms_abi)) void PostQuitMessage(int code) { wingui::post_quit(code); }

// ---- gdi32 exports ----
extern "C" __attribute__((ms_abi)) int Rectangle(void *dc, int l, int t, int r, int b) {
    (void)dc;
    for (int x = l; x < r; x++) { vga13::put(x, t, 255); vga13::put(x, b, 255); }
    for (int y = t; y < b; y++) { vga13::put(l, y, 255); vga13::put(r, y, 255); }
    return 1;
}

extern "C" __attribute__((ms_abi)) int FillRect(void *dc, const void *rect, void *brush) {
    (void)dc; (void)brush;
    const int *rc = (const int *)rect;
    vga13::rect_fill(rc[0], rc[1], rc[2] - rc[0], rc[3] - rc[1], 0x9C);
    return 1;
}

extern "C" __attribute__((ms_abi)) int TextOutA2(void *dc, int x, int y, const char *s, int len) {
    (void)dc;
    for (int i = 0; i < len && s[i]; i++) {
        char c[2] = { s[i], 0 };
        wingui::text(x + i * 8, y, c, 255, 0);
    }
    return 1;
}

// ---- kernel32 exports ----
extern "C" __attribute__((ms_abi)) unsigned GetTickCount(void) { return (unsigned)plat_millis(); }

extern "C" __attribute__((ms_abi)) void *GetModuleHandleA(const char *name) {
    (void)name;
    return (void *)0x400000;
}

extern "C" __attribute__((ms_abi)) const char *GetCommandLineA(void) { return "donos.exe"; }
