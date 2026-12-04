#include "donos.h"

namespace fs {

struct Entry {
    char name[32];
    char data[1024];
    int  size;
    int  used;
};

static const int MAX_FILES = 16;
static Entry g_files[MAX_FILES];

static Entry *find(const char *name);
int write(const char *name, const char *data);

static int use_donfs = 0;
static int use_ext2 = 0;

void init() {
    memset(g_files, 0, sizeof(g_files));
    use_ext2 = 0;
    if (donfs::mounted()) { use_donfs = 1; return; }
    if (ext2::mounted()) { use_donfs = 0; use_ext2 = 1; return; }
    use_donfs = 0;
    // 预置两个示例文件, 方便 dir / del 演示
    write("motd.txt", "DONOS: a black screen, one blinking cursor, three commands.");
    write("readme.txt", "dir - list current folder | del [name...] - delete | catch [file] - dump session log");
}

int size(const char *name) {
    if (use_ext2) return ext2::size(name);
    if (use_donfs) return donfs::size(name);
    Entry *e = find(name);
    return e ? e->size : -1;
}

int clear_all() {
    if (use_ext2) return ext2::clear_all();
    if (use_donfs) return donfs::clear_all();
    int n = 0;
    for (int i = 0; i < MAX_FILES; i++)
        if (g_files[i].used) { g_files[i].used = 0; g_files[i].size = 0; n++; }
    return n;
}

static Entry *find(const char *name) {
    for (int i = 0; i < MAX_FILES; i++)
        if (g_files[i].used && kstrcmp(g_files[i].name, name) == 0) return &g_files[i];
    return 0;
}

int list(char names[][32], int max) {
    if (use_ext2) return ext2::list(names, max);
    if (use_donfs) return donfs::list(names, max);
    int n = 0;
    for (int i = 0; i < MAX_FILES && n < max; i++)
        if (g_files[i].used) kstrcpy(names[n++], g_files[i].name);
    return n;
}

int write(const char *name, const char *data) {
    if (!name || !*name) return -1;
    if (use_ext2) return ext2::write(name, data);
    if (use_donfs) return donfs::write(name, data);
    Entry *e = find(name);
    if (!e) {
        for (int i = 0; i < MAX_FILES; i++) if (!g_files[i].used) { e = &g_files[i]; break; }
    }
    if (!e) return -2;
    e->used = 1;
    kstrncpy(e->name, name, sizeof(e->name) - 1);
    size_t n = kstrlen(data);
    if (n > sizeof(e->data) - 1) n = sizeof(e->data) - 1;
    memcpy(e->data, data, n);
    e->data[n] = 0;
    e->size = (int)n;
    return 0;
}

int read(const char *name, char *out, int max) {
    if (use_ext2) return ext2::read(name, out, max);
    if (use_donfs) return donfs::read(name, out, max);
    Entry *e = find(name);
    if (!e) return -1;
    int n = e->size < max - 1 ? e->size : max - 1;
    memcpy(out, e->data, (size_t)n);
    out[n] = 0;
    return n;
}

int remove(const char *name) {
    if (use_ext2) return ext2::remove(name);
    if (use_donfs) return donfs::remove(name);
    Entry *e = find(name);
    if (!e) return -1;
    e->used = 0;
    e->size = 0;
    return 0;
}

int count() {
    if (use_ext2) { char names[64][32]; return ext2::list(names, 64); }
    if (use_donfs) { char names[64][32]; return donfs::list(names, 64); }
    int n = 0;
    for (int i = 0; i < MAX_FILES; i++) if (g_files[i].used) n++;
    return n;
}

} // namespace fs
