// DONOS Windows 风格注册表: 内存表 + DONFS 持久化 (registry.dat)
#include "donos.h"

namespace registry {

#define MAX_KEYS 64
#define KEY_LEN 96
#define VAL_LEN 128

struct Item {
    char key[KEY_LEN];
    char val[VAL_LEN];
    int used;
};

static Item g_items[MAX_KEYS];
static int g_count = 0;
static int g_loaded = 0;

static void persist() {
    static char buf[8192];
    int n = 0;
    for (int i = 0; i < g_count; i++) {
        if (!g_items[i].used) continue;
        const char *k = g_items[i].key;
        const char *v = g_items[i].val;
        while (*k && n < (int)sizeof(buf) - 2) buf[n++] = *k++;
        if (n < (int)sizeof(buf) - 2) buf[n++] = '=';
        while (*v && n < (int)sizeof(buf) - 2) buf[n++] = *v++;
        if (n < (int)sizeof(buf) - 2) buf[n++] = '\n';
    }
    buf[n] = 0;
    fs::write("registry.dat", buf);
}

void init() {
    if (g_loaded) return;
    g_loaded = 1;
    g_count = 0;
    static char buf[8192];
    int n = fs::read("registry.dat", buf, sizeof(buf));
    if (n <= 0) {
        // 默认键
        set("HKLM\\Software\\DONOS\\Version", "0.3.1");
        set("HKLM\\Software\\DONOS\\Arch", "x86_64");
        set("HKLM\\Software\\DONOS\\Win10Layer", "enabled");
        set("HKCU\\Desktop\\Wallpaper", "donos");
        return;
    }
    int i = 0, cnt = 0;
    while (i < n && cnt < MAX_KEYS) {
        int ks = i;
        while (i < n && buf[i] != '=') i++;
        int ke = i;
        if (i < n) i++;
        int vs = i;
        while (i < n && buf[i] != '\n') i++;
        int ve = i;
        if (i < n) i++;
        if (ke > ks && cnt < MAX_KEYS) {
            int kl = ke - ks; if (kl > KEY_LEN - 1) kl = KEY_LEN - 1;
            memcpy(g_items[cnt].key, buf + ks, kl);
            g_items[cnt].key[kl] = 0;
            int vl = ve - vs; if (vl > VAL_LEN - 1) vl = VAL_LEN - 1;
            memcpy(g_items[cnt].val, buf + vs, vl);
            g_items[cnt].val[vl] = 0;
            g_items[cnt].used = 1;
            cnt++;
        }
    }
    g_count = cnt;
}

int set(const char *key, const char *val) {
    for (int i = 0; i < g_count; i++) {
        if (g_items[i].used && kstrcmp(g_items[i].key, key) == 0) {
            kstrncpy(g_items[i].val, val, VAL_LEN - 1);
            persist();
            return 0;
        }
    }
    if (g_count >= MAX_KEYS) return -1;
    kstrncpy(g_items[g_count].key, key, KEY_LEN - 1);
    kstrncpy(g_items[g_count].val, val, VAL_LEN - 1);
    g_items[g_count].used = 1;
    g_count++;
    persist();
    return 0;
}

int get(const char *key, char *out, int max) {
    for (int i = 0; i < g_count; i++) {
        if (g_items[i].used && kstrcmp(g_items[i].key, key) == 0) {
            kstrncpy(out, g_items[i].val, max - 1);
            return 0;
        }
    }
    return -1;
}

int del(const char *key) {
    for (int i = 0; i < g_count; i++) {
        if (g_items[i].used && kstrcmp(g_items[i].key, key) == 0) {
            g_items[i].used = 0;
            persist();
            return 0;
        }
    }
    return -1;
}

void dump() {
    for (int i = 0; i < g_count; i++) {
        if (!g_items[i].used) continue;
        con::printf("  %-44s = %s\n", g_items[i].key, g_items[i].val);
    }
}

int count() {
    int n = 0;
    for (int i = 0; i < g_count; i++) if (g_items[i].used) n++;
    return n;
}

} // namespace registry
