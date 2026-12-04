// arm64 安卓 12 风格桌面 (framebuffer 软件绘制)
// 图标用 Material You 风格的圆角方块 + 几何符号, 没有外部图片资源。
#include "donos.h"

namespace gui {

static uint32_t *P;
static int W, H;

static inline void px(int x, int y, uint32_t c) {
    if (x < 0 || y < 0 || x >= W || y >= H) return;
    P[y * W + x] = c;
}

static void rect(int x, int y, int w, int h, uint32_t c) {
    for (int j = 0; j < h; j++) for (int i = 0; i < w; i++) px(x + i, y + j, c);
}

static void circle(int cx, int cy, int r, uint32_t c) {
    for (int j = -r; j <= r; j++)
        for (int i = -r; i <= r; i++)
            if (i * i + j * j <= r * r) px(cx + i, cy + j, c);
}

static void ring(int cx, int cy, int r, int th, uint32_t c) {
    for (int j = -r; j <= r; j++)
        for (int i = -r; i <= r; i++) {
            int d2 = i * i + j * j;
            if (d2 <= r * r && d2 >= (r - th) * (r - th)) px(cx + i, cy + j, c);
        }
}

static void round_rect(int x, int y, int w, int h, int r, uint32_t c) {
    for (int j = 0; j < h; j++)
        for (int i = 0; i < w; i++) {
            int dx = i < r ? r - i : (i >= w - r ? i - (w - r - 1) : 0);
            int dy = j < r ? r - j : (j >= h - r ? j - (h - r - 1) : 0);
            if (dx && dy) {
                if (dx * dx + dy * dy > r * r) continue;
            }
            px(x + i, y + j, c);
        }
}

static void vgrad(int x, int y, int w, int h, uint32_t c1, uint32_t c2) {
    for (int j = 0; j < h; j++) {
        int t = j * 255 / (h ? h : 1);
        uint32_t r = (((c1 >> 16) & 0xFF) * (255 - t) + ((c2 >> 16) & 0xFF) * t) / 255;
        uint32_t g = (((c1 >> 8) & 0xFF) * (255 - t) + ((c2 >> 8) & 0xFF) * t) / 255;
        uint32_t b = ((c1 & 0xFF) * (255 - t) + (c2 & 0xFF) * t) / 255;
        for (int i = 0; i < w; i++) px(x + i, y + j, (r << 16) | (g << 8) | b);
    }
}

static void delay(int ms) { plat_sleep_ms(ms); }

// 开机动画: 白色圆环由小放大 + 淡入
static void boot_anim() {
    int cx = W / 2, cy = H / 2;
    for (int step = 0; step < 24; step++) {
        rect(0, 0, W, H, 0x1C1B1F);
        int r = 16 + step * 5;
        ring(cx, cy, r, 6, 0xFFFFFF);
        if (step == 23) {
            circle(cx, cy, 14, 0x8AB4F8);
        }
        delay(16);
    }
    delay(120);
}

// 一个 Material You 风格图标: 圆角方块 + 简单符号
static void icon(int x, int y, uint32_t bg, int kind) {
    round_rect(x, y, 128, 128, 32, bg);
    int cx = x + 64, cy = y + 64;
    uint32_t fg = 0xFFFFFF;
    switch (kind) {
        case 0:  // 电话: 简化为圆 + 斜杠
            circle(cx, cy, 30, fg);
            circle(cx, cy, 18, bg);
            rect(cx - 4, cy + 20, 8, 22, fg);
            break;
        case 1:  // 消息: 圆角矩形 + 点
            round_rect(cx - 34, cy - 26, 68, 48, 14, fg);
            circle(cx - 18, cy - 2, 6, bg);
            circle(cx, cy - 2, 6, bg);
            circle(cx + 18, cy - 2, 6, bg);
            rect(cx - 10, cy + 22, 8, 12, fg);
            break;
        case 2:  // 相机: 机身 + 镜头
            round_rect(cx - 36, cy - 24, 72, 52, 12, fg);
            circle(cx, cy + 2, 18, bg);
            circle(cx, cy + 2, 10, fg);
            break;
        case 3:  // 浏览器: 球 + 经线
            circle(cx, cy, 30, fg);
            circle(cx, cy, 24, bg);
            rect(cx - 1, cy - 30, 2, 60, fg);
            rect(cx - 30, cy - 1, 60, 2, fg);
            break;
        case 4:  // 设置: 齿轮
            circle(cx, cy, 28, fg);
            circle(cx, cy, 14, bg);
            for (int a = 0; a < 8; a++) {
                int dx = (a % 4 == 0) ? 34 : ((a % 4 == 1) ? 24 : -34);
                int dy = (a % 4 == 2) ? 34 : ((a % 4 == 3) ? 24 : -34);
                rect(cx + dx - 4, cy + dy - 4, 8, 8, fg);
            }
            break;
        case 5:  // 时钟: 圆 + 指针
            circle(cx, cy, 30, fg);
            circle(cx, cy, 24, bg);
            rect(cx - 2, cy - 18, 4, 20, fg);
            rect(cx, cy - 2, 18, 4, fg);
            break;
        case 6:  // 音乐: 圆 + 竖线
            circle(cx - 10, cy + 16, 12, fg);
            circle(cx + 16, cy + 10, 12, fg);
            rect(cx + 24, cy - 30, 5, 40, fg);
            rect(cx - 2, cy - 26, 5, 42, fg);
            break;
        default: // 文件: 折角矩形
            round_rect(cx - 26, cy - 30, 52, 60, 8, fg);
            rect(cx - 16, cy - 12, 32, 4, bg);
            rect(cx - 16, cy - 2, 32, 4, bg);
            rect(cx - 16, cy + 8, 24, 4, bg);
            break;
    }
}

static void status_bar(int tick) {
    vgrad(0, 0, W, 56, 0x1C1B1F, 0x1C1B1F);
    // 时间 (用方块数字风格: 直接画 4 个圆点占位 + 文字用 VGA 无, 改为图形)
    int x = 24;
    round_rect(x, 18, 12, 18, 3, 0xFFFFFF);        // 小时十位
    round_rect(x + 18, 18, 12, 18, 3, 0xFFFFFF);
    rect(x + 34, 24, 4, 4, 0xFFFFFF);              // 冒号
    round_rect(x + 42, 18, 12, 18, 3, 0xFFFFFF);
    round_rect(x + 60, 18, 12, 18, 3, 0xFFFFFF);
    // 信号条
    int bx = W - 190;
    for (int i = 0; i < 4; i++) rect(bx + i * 9, 34 - i * 6, 6, 6 + i * 6, 0xFFFFFF);
    // WiFi 弧
    for (int r = 8; r <= 20; r += 6) ring(bx + 90, 34, r, 2, 0xFFFFFF);
    // 电池
    round_rect(W - 70, 20, 44, 22, 4, 0xFFFFFF);
    rect(W - 66, 24, 30, 14, 0x4CAF50);
    rect(W - 24, 26, 4, 10, 0xFFFFFF);
    (void)tick;
}

static void nav_bar() {
    int y = H - 64;
    rect(0, y, W, 64, 0x1C1B1F);
    // 返回三角形
    for (int i = 0; i < 22; i++) {
        int w = i * 2;
        rect(W / 2 - 220 + (22 - i), y + 22 - i / 2, w, 2, 0xFFFFFF);
        rect(W / 2 - 220 + (22 - i), y + 42 + i / 2, w, 2, 0xFFFFFF);
    }
    // Home 圆
    ring(W / 2, y + 32, 18, 3, 0xFFFFFF);
    // 最近任务方块
    round_rect(W / 2 + 190, y + 14, 30, 36, 6, 0xFFFFFF);
}

void draw_desktop() {
    W = fb::width(); H = fb::height();
    if (!W || !H) return;
    P = fb::pixels();

    // 壁纸: 深色竖向渐变
    vgrad(0, 0, W, H, 0x2A2A3A, 0x101018);

    status_bar(0);

    // 图标网格 4 列
    const uint32_t colors[8] = { 0x8AB4F8, 0x81C995, 0xFDD663, 0xC58AF9,
                                 0xF28B82, 0x78D9EC, 0xFFB74D, 0xA5A5A5 };
    int cols = 4, cell = 220, gw = cols * cell;
    int gx = (W - gw) / 2 + 30, gy = 180;

    for (int i = 0; i < 8; i++) {
        int cx = gx + (i % cols) * cell;
        int cy = gy + (i / cols) * 200;
        icon(cx, cy, colors[i], i);
        // 图标下的小横条 (占位应用名)
        rect(cx + 24, cy + 150, 80, 8, 0x9E9E9E);
        delay(40);   // 逐个淡入的效果
    }

    nav_bar();
}

void boot() {
    W = fb::width(); H = fb::height();
    if (!W || !H) return;
    P = fb::pixels();
    boot_anim();
}

} // namespace gui
