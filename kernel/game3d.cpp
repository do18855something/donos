// DONOS 图形 3D: VGA 13h (320x200x256) 旋转实心/线框立方体
#include "donos.h"

namespace game3d {

struct V3 { int x, y, z; };

static const V3 CUBE[8] = {
    { -100, -100, -100 }, {  100, -100, -100 },
    {  100,  100, -100 }, { -100,  100, -100 },
    { -100, -100,  100 }, {  100, -100,  100 },
    {  100,  100,  100 }, { -100,  100,  100 },
};

static const int EDGES[12][2] = {
    {0,1},{1,2},{2,3},{3,0},{4,5},{5,6},{6,7},{7,4},
    {0,4},{1,5},{2,6},{3,7}
};

static int isin(int deg) {
    static const int tab[91] = {
        0,4,9,13,18,22,27,31,36,40,45,49,53,58,62,66,71,75,79,83,
        87,91,95,99,103,106,110,114,117,121,124,127,131,134,137,140,
        143,146,149,152,154,157,159,162,164,166,168,170,172,174,176,
        177,179,180,181,182,183,184,185,186,187,187,188,188,189,189,
        189,190,190,190,190,190,190,190,191,190,190,190,190,190,190,
        189,189,189,188,188,187,187,186,185,184
    };
    deg %= 360; if (deg < 0) deg += 360;
    if (deg <= 90) return tab[deg];
    if (deg <= 180) return tab[180 - deg];
    if (deg <= 270) return -tab[deg - 180];
    return -tab[360 - deg];
}
static int icos(int deg) { return isin(deg + 90); }

static void project(int ax, int ay, int az, int px[8], int py[8], int pz[8]) {
    int sx = isin(ax), cx = icos(ax);
    int sy = isin(ay), cy = icos(ay);
    int sz = isin(az), cz = icos(az);
    for (int i = 0; i < 8; i++) {
        int x = CUBE[i].x, y = CUBE[i].y, z = CUBE[i].z;
        int y1 = (y * cx - z * sx) >> 8;
        int z1 = (y * sx + z * cx) >> 8;
        int x2 = (x * cy + z1 * sy) >> 8;
        int z2 = (-x * sy + z1 * cy) >> 8;
        int x3 = (x2 * cz - y1 * sz) >> 8;
        int y3 = (x2 * sz + y1 * cz) >> 8;
        int d = z2 + 360;
        if (d < 60) d = 60;
        px[i] = (x3 * 260) / d + 160;
        py[i] = (y3 * 260) / d + 100;
        pz[i] = z2;
    }
}

// 按 z 排序后画三角形 (简单填充)
static void fill_tri(int x0, int y0, int x1, int y1, int x2, int y2, uint8_t c) {
    int miny = y0 < y1 ? (y0 < y2 ? y0 : y2) : (y1 < y2 ? y1 : y2);
    int maxy = y0 > y1 ? (y0 > y2 ? y0 : y2) : (y1 > y2 ? y1 : y2);
    for (int y = miny; y <= maxy; y++) {
        int xs[3], n = 0;
        for (int e = 0; e < 3; e++) {
            int ax = e == 0 ? x0 : (e == 1 ? x1 : x2);
            int ay = e == 0 ? y0 : (e == 1 ? y1 : y2);
            int bx = e == 0 ? x1 : (e == 1 ? x2 : x0);
            int by = e == 0 ? y1 : (e == 1 ? y2 : y0);
            if ((ay <= y && by > y) || (by <= y && ay > y)) {
                int x = ax + (y - ay) * (bx - ax) / (by - ay);
                if (n < 3) xs[n++] = x;
            }
        }
        if (n >= 2) {
            int a = xs[0] < xs[1] ? xs[0] : xs[1];
            int b = xs[0] < xs[1] ? xs[1] : xs[0];
            for (int x = a; x <= b; x++) vga13::put(x, y, c);
        }
    }
}

static void render(int ax, int ay, int az) {
    int px[8], py[8], pz[8];
    project(ax, ay, az, px, py, pz);
    vga13::clear(0);
    // 背景网格
    for (int x = 0; x < 320; x += 32) vga13::line(x, 0, x, 199, 1);
    for (int y = 0; y < 200; y += 32) vga13::line(0, y, 319, y, 1);

    // 立方体 6 个面 (按深度填色)
    static const int FACES[6][4] = {
        {0,1,2,3},{4,5,6,7},{0,1,5,4},{2,3,7,6},{0,3,7,4},{1,2,6,5}
    };
    static const uint8_t FCOL[6] = { 200, 160, 130, 100, 70, 40 };
    int fz[6];
    for (int f = 0; f < 6; f++) {
        fz[f] = (pz[FACES[f][0]] + pz[FACES[f][1]] + pz[FACES[f][2]] + pz[FACES[f][3]]) / 4;
    }
    // 简单排序 (6 个)
    for (int i = 0; i < 6; i++)
        for (int j = i + 1; j < 6; j++)
            if (fz[i] > fz[j]) {
                int t = fz[i]; fz[i] = fz[j]; fz[j] = t;
                for (int k = 0; k < 4; k++) { int t2 = FACES[i][k]; ((int*)FACES)[i*4+k] = FACES[j][k]; ((int*)FACES)[j*4+k] = t2; }
                uint8_t c = FCOL[i]; ((uint8_t*)FCOL)[i] = FCOL[j]; ((uint8_t*)FCOL)[j] = c;
            }
    for (int f = 0; f < 6; f++) {
        int a = FACES[f][0], b = FACES[f][1], c = FACES[f][2], d = FACES[f][3];
        fill_tri(px[a], py[a], px[b], py[b], px[c], py[c], FCOL[f]);
        fill_tri(px[a], py[a], px[c], py[c], px[d], py[d], FCOL[f]);
    }
    // 边线
    for (int e = 0; e < 12; e++) {
        int a = EDGES[e][0], b = EDGES[e][1];
        vga13::line(px[a], py[a], px[b], py[b], 255);
    }
}

void run() {
    vga13::set_mode13();
    int ax = 20, ay = 35, az = 10;
    for (int frame = 0; frame < 100000; frame++) {
        render(ax, ay, az);
        int k = plat_getkey();
        if (k == 27) break;
        if (k == 'a' || k == 'A') ay -= 6;
        if (k == 'd' || k == 'D') ay += 6;
        if (k == 'w' || k == 'W') ax -= 6;
        if (k == 's' || k == 'S') ax += 6;
        ay += 2;
        if (ay >= 360) ay -= 360;
        plat_sleep_ms(30);
    }
    vga13::set_text_mode();
    con::clear();
    con::place_cursor(0, 0);
    con::puts("game: bye\n");
}

} // namespace game3d
