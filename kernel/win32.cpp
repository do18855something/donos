// DONOS 最小 Win32/Win64 API 子集 (给 PE 程序用)
// 只实现文本/GDI 级别, 不是完整 Windows API; 真实 Win10 程序依赖的 API 远多于此。
#include "donos.h"

namespace win32 {

extern "C" __attribute__((ms_abi)) int WriteFile(int h, const void *buf, unsigned len, unsigned *written, void *ov);

// ---- 控制台/文件 ----
extern "C" __attribute__((ms_abi)) void ExitProcess(unsigned code) {
    con::printf("\n[win32] ExitProcess(%u)\n", code);
#if defined(__x86_64__)
    for (;;) asm volatile("hlt");
#else
    for (;;) { }
#endif
}

extern "C" __attribute__((ms_abi)) int GetStdHandle(int which) {
    (void)which;
    return 1;
}

extern "C" __attribute__((ms_abi)) int WriteConsoleA(int h, const void *buf, unsigned len,
                                                     unsigned *written, void *res) {
    return WriteFile(h, buf, len, written, res);
}

extern "C" __attribute__((ms_abi)) void Sleep(unsigned ms) { plat_sleep_ms(ms); }

// ---- 图形: 在 VGA 文本上画一个对话框 ----
static void draw_box(int x, int y, int w, int h, const char *title) {
    // 边框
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
    // 标题 (居中)
    int tl = (int)kstrlen(title);
    if (tl > w - 4) tl = w - 4;
    int tx = x + 1 + (w - 2 - tl) / 2;
    con::place_cursor(tx, y);
    for (int i = 0; i < tl; i++) con::putc(title[i]);
}

static void draw_text(int x, int y, const char *s) {
    con::place_cursor(x, y);
    con::puts(s);
}

extern "C" __attribute__((ms_abi)) int MessageBoxA(void *hwnd, const char *text,
                                                   const char *caption, unsigned type) {
    (void)hwnd; (void)type;
    int w = 44, h = 9;
    int x = (con::cols() - w) / 2;
    int y = (con::rows() - h) / 2;
    if (x < 0) x = 0;
    if (y < 0) y = 0;
    draw_box(x, y, w, h, caption ? caption : "DONOS");
    // 正文按行显示
    int row = 1, col = 0;
    if (text) {
        for (const char *p = text; *p && row < h - 2; p++) {
            if (*p == '\n') { row++; col = 0; continue; }
            if (col < w - 4) {
                con::place_cursor(x + 2 + col, y + row);
                con::putc(*p);
                col++;
            }
        }
    }
    draw_text(x + w - 8, y + h - 2, "[ OK ]");
    // 等一个按键 (最多 3 秒)
    for (int i = 0; i < 300; i++) {
        int k = plat_getkey();
        if (k != KEY_NONE) break;
        plat_sleep_ms(10);
    }
    // 清掉对话框区域
    for (int r = 0; r < h; r++) {
        con::place_cursor(x, y + r);
        for (int i = 0; i < w; i++) con::putc(' ');
    }
    con::place_cursor(0, con::rows() - 1);
    return 1;   // IDOK
}

extern "C" __attribute__((ms_abi)) int MessageBeep(unsigned type) { (void)type; return 1; }

// ---- GDI 简化 (直接写控制台) ----
extern "C" __attribute__((ms_abi)) void *GetDC(void *hwnd) { (void)hwnd; return (void *)1; }
extern "C" __attribute__((ms_abi)) int ReleaseDC(void *hwnd, void *dc) { (void)hwnd; (void)dc; return 1; }
extern "C" __attribute__((ms_abi)) int TextOutA(void *dc, int x, int y, const char *s, int len) {
    (void)dc;
    con::place_cursor(x, y);
    for (int i = 0; i < len && s[i]; i++) con::putc(s[i]);
    return 1;
}

// ---- API 表 ----
struct ApiEntry { const char *name; void *fn; };
static ApiEntry g_apis[] = {
    { "ExitProcess",    (void *)ExitProcess },
    { "GetStdHandle",   (void *)GetStdHandle },
    { "WriteFile",      (void *)WriteFile },
    { "WriteConsoleA",  (void *)WriteConsoleA },
    { "Sleep",          (void *)Sleep },
    { "MessageBoxA",    (void *)MessageBoxA },
    { "MessageBeep",    (void *)MessageBeep },
    { "GetDC",          (void *)GetDC },
    { "ReleaseDC",      (void *)ReleaseDC },
    { "TextOutA",       (void *)TextOutA },
};

void *resolve(const char *name) {
    for (unsigned i = 0; i < sizeof(g_apis) / sizeof(g_apis[0]); i++)
        if (kstrcmp(g_apis[i].name, name) == 0) return g_apis[i].fn;
    return 0;
}

} // namespace win32
