#include "donos.h"

namespace log {

static const int MAXL = 128;
static const int MAXC = 160;

static char g_l[MAXL][MAXC];
static int  g_n = 0;          // 累计写入行数
static bool g_cap = true;

void init() {
    g_n = 0;
    g_cap = true;
}

void add(const char *s) {
    if (!g_cap) return;
    kstrncpy(g_l[g_n % MAXL], s, MAXC - 1);
    g_l[g_n % MAXL][MAXC - 1] = 0;
    g_n++;
}

int count() { return g_n < MAXL ? g_n : MAXL; }

const char *line(int i) {           // i = 1..count, 1 为最早一行
    if (i < 1) return "";
    int start = g_n > MAXL ? g_n - MAXL : 0;
    int idx = start + i - 1;
    return g_l[idx % MAXL];
}

int total() { return g_n; }

void clear() { g_n = 0; }

void set_capture(bool on) { g_cap = on; }
bool capturing() { return g_cap; }

} // namespace log
