// VGA 模式 13h (320x200x256) 图形模式切换 + 像素绘制
#include "donos.h"

namespace vga13 {

static volatile uint8_t *g_fb = (volatile uint8_t *)0xA0000;
static int g_on = 0;

static inline void outb(uint16_t p, uint8_t v) { asm volatile("outb %0, %1" ::"a"(v), "Nd"(p)); }
static inline uint8_t inb(uint16_t p) { uint8_t r; asm volatile("inb %1, %0" : "=a"(r) : "Nd"(p)); return r; }

static const uint8_t SEQ[5]  = { 0x03, 0x01, 0x0F, 0x00, 0x0E };
static const uint8_t CRTC[25] = {
    0x5F,0x4F,0x50,0x82,0x54,0x80,0xBF,0x1F,0x00,0x41,0x00,0x00,0x00,0x00,
    0x00,0x00,0x9C,0x0E,0x8F,0x28,0x40,0x96,0xB9,0xA3,0xFF
};
static const uint8_t GC[9]  = { 0x00,0x00,0x00,0x00,0x00,0x40,0x05,0x0F,0xFF };
static const uint8_t AC[21] = {
    0x00,0x01,0x02,0x03,0x04,0x05,0x06,0x07,0x08,0x09,0x0A,0x0B,0x0C,0x0D,
    0x0E,0x0F,0x41,0x00,0x0F,0x00,0x00
};

void set_mode13() {
    outb(0x3C2, 0x63);
    for (int i = 0; i < 5; i++) { outb(0x3C4, i); outb(0x3C5, SEQ[i]); }
    outb(0x3CE, 0x06); outb(0x3CF, 0x05);
    for (int i = 0; i < 25; i++) { outb(0x3D4, i); outb(0x3D5, CRTC[i]); }
    for (int i = 0; i < 9; i++) { outb(0x3CE, i); outb(0x3CF, GC[i]); }
    for (int i = 0; i < 21; i++) { (void)inb(0x3DA); outb(0x3C0, i); outb(0x3C0, AC[i]); }
    outb(0x3C0, 0x20);
    // 调色板: 0..255 -> 6bit RGB
    outb(0x3C8, 0);
    for (int i = 0; i < 256; i++) {
        outb(0x3C9, (uint8_t)((i & 0xE0) >> 3));
        outb(0x3C9, (uint8_t)((i & 0x1C) << 3));
        outb(0x3C9, (uint8_t)((i & 0x03) << 6));
    }
    g_on = 1;
}

void set_text_mode() {
    // 恢复 80x25 文本
    outb(0x3C2, 0x67);
    const uint8_t seq[] = { 0x03,0x00,0x03,0x00,0x02 };
    for (int i = 0; i < 5; i++) { outb(0x3C4, i); outb(0x3C5, seq[i]); }
    outb(0x3CE, 0x06); outb(0x3CF, 0x00);
    const uint8_t crtc[] = {
        0x5F,0x4F,0x50,0x82,0x55,0x81,0xBF,0x1F,0x00,0x4F,0x0D,0x0E,0x00,0x00,
        0x00,0x00,0x9C,0x0E,0x8F,0x28,0x1F,0x96,0xB9,0xA3,0xFF
    };
    for (int i = 0; i < 25; i++) { outb(0x3D4, i); outb(0x3D5, crtc[i]); }
    const uint8_t gc[] = { 0x00,0x00,0x00,0x00,0x00,0x10,0x00,0x0F,0xFF };
    for (int i = 0; i < 9; i++) { outb(0x3CE, i); outb(0x3CF, gc[i]); }
    const uint8_t ac[] = { 0,1,2,3,4,5,6,7,8,9,10,11,12,13,14,15,0x0C,0,0x0F,0,0 };
    for (int i = 0; i < 21; i++) { (void)inb(0x3DA); outb(0x3C0, i); outb(0x3C0, ac[i]); }
    outb(0x3C0, 0x20);
    outb(0x3C8, 0);
    for (int i = 0; i < 256; i++) {
        outb(0x3C9, (uint8_t)(i >> 2));
        outb(0x3C9, (uint8_t)(i >> 2));
        outb(0x3C9, (uint8_t)(i >> 2));
    }
    g_on = 0;
}

int width() { return 320; }
int height() { return 200; }

void clear(uint8_t c) {
    for (int i = 0; i < 320 * 200; i++) g_fb[i] = c;
}

void put(int x, int y, uint8_t c) {
    if (x < 0 || y < 0 || x >= 320 || y >= 200) return;
    g_fb[y * 320 + x] = c;
}

void line(int x0, int y0, int x1, int y1, uint8_t c) {
    int dx = x1 - x0, dy = y1 - y0;
    int sx = dx > 0 ? 1 : -1, sy = dy > 0 ? 1 : -1;
    if (dx < 0) dx = -dx;
    if (dy < 0) dy = -dy;
    int err = (dx > dy ? dx : -dy) / 2;
    for (;;) {
        put(x0, y0, c);
        if (x0 == x1 && y0 == y1) break;
        int e2 = err;
        if (e2 > -dx) { err -= dy; x0 += sx; }
        if (e2 < dy)  { err += dx; y0 += sy; }
    }
}

void rect_fill(int x, int y, int w, int h, uint8_t c) {
    for (int j = 0; j < h; j++)
        for (int i = 0; i < w; i++) put(x + i, y + j, c);
}

void flush() { /* 直接写显存, 无需提交 */ }
int active() { return g_on; }

} // namespace vga13
