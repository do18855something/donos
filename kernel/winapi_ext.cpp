// DONOS Windows 兼容层扩展: TLS / SEH 表 / 文件 API
#include "donos.h"

// ---------------- TLS ----------------
// x64 用 GS 段基址指向线程环境块; 这里给 PE 的 TLS 目录分配一块并设置 GS base.
namespace winapi {

static uint8_t g_tls_block[4096] __attribute__((aligned(64)));
static uint64_t g_tls_size = 0;
static int g_tls_ready = 0;

#if defined(__x86_64__)
static inline void wrmsr(uint32_t msr, uint64_t v) {
    uint32_t lo = (uint32_t)v, hi = (uint32_t)(v >> 32);
    asm volatile("wrmsr" ::"c"(msr), "a"(lo), "d"(hi));
}
static inline uint64_t rdmsr(uint32_t msr) {
    uint32_t lo, hi;
    asm volatile("rdmsr" : "=a"(lo), "=d"(hi) : "c"(msr));
    return ((uint64_t)hi << 32) | lo;
}
#endif

// 初始化 TLS: total = 原始数据 + 零填充
bool tls_init(const void *raw, uint32_t raw_size, uint32_t zero_fill) {
    uint32_t total = raw_size + zero_fill;
    if (total > sizeof(g_tls_block)) total = sizeof(g_tls_block);
    memset(g_tls_block, 0, sizeof(g_tls_block));
    if (raw && raw_size) memcpy(g_tls_block, raw, raw_size);
    g_tls_size = total;
    g_tls_ready = 1;
#if defined(__x86_64__)
    wrmsr(0xC0000101, (uint64_t)(uintptr_t)g_tls_block);   // IA32_GS_BASE
#endif
    return true;
}

void *tls_block() { return g_tls_block; }
uint64_t tls_size() { return g_tls_size; }
int tls_ready() { return g_tls_ready; }

#if defined(__x86_64__)
uint64_t gs_base() { return rdmsr(0xC0000101); }
#else
uint64_t gs_base() { return 0; }
#endif

// ---------------- SEH (x64 异常表) ----------------
struct SehEntry { uint32_t begin, end, handler; };

static SehEntry g_seh[32];
static int g_seh_count = 0;

void seh_register(const void *pdata, uint32_t size) {
    g_seh_count = 0;
    if (!pdata || !size) return;
    int n = (int)(size / 12);
    if (n > 32) n = 32;
    for (int i = 0; i < n; i++) {
        const uint8_t *p = (const uint8_t *)pdata + i * 12;
        g_seh[i].begin = *(const uint32_t *)p;
        g_seh[i].end = *(const uint32_t *)(p + 4);
        g_seh[i].handler = *(const uint32_t *)(p + 8);
    }
    g_seh_count = n;
}

int seh_count() { return g_seh_count; }

// ---------------- 文件 API ----------------
struct FileHandle {
    char name[64];
    int  used;
    int  pos;
    int  size;
};

static FileHandle g_files[16];

static FileHandle *alloc_handle() {
    for (int i = 0; i < 16; i++) if (!g_files[i].used) return &g_files[i];
    return 0;
}

} // namespace winapi

extern "C" __attribute__((ms_abi)) void *CreateFileA(const char *path, unsigned access,
                                                     unsigned share, void *sa,
                                                     unsigned disposition, unsigned flags,
                                                     void *tmpl) {
    (void)access; (void)share; (void)sa; (void)disposition; (void)flags; (void)tmpl;
    winapi::FileHandle *h = winapi::alloc_handle();
    if (!h) return (void *)-1;
    const char *p = path;
    if (p && p[0] == '\\' && p[1] == '\\') p += 2;    // 去掉 \\?\ 前缀
    if (!p) p = "";
    kstrncpy(h->name, p, 63);
    h->used = 1;
    h->pos = 0;
    h->size = fs::size(p);
    if (h->size < 0) h->size = 0;
    return (void *)h;
}

extern "C" __attribute__((ms_abi)) int ReadFile(void *handle, void *buf, unsigned len,
                                                unsigned *read, void *ov) {
    (void)ov;
    winapi::FileHandle *h = (winapi::FileHandle *)handle;
    if (!h || !h->used) return 0;
    static char tmp[8192];
    int n = fs::read(h->name, tmp, sizeof(tmp));
    if (n < 0) return 0;
    if (h->pos >= n) { if (read) *read = 0; return 1; }
    unsigned avail = (unsigned)(n - h->pos);
    unsigned take = len < avail ? len : avail;
    memcpy(buf, tmp + h->pos, take);
    h->pos += (int)take;
    if (read) *read = take;
    return 1;
}

extern "C" __attribute__((ms_abi)) int WriteFile(void *handle, const void *buf, unsigned len,
                                                 unsigned *written, void *ov) {
    (void)ov;
    winapi::FileHandle *h = (winapi::FileHandle *)handle;
    if (!h || !h->used) return 0;
    static char tmp[8192];
    int n = fs::read(h->name, tmp, sizeof(tmp));
    if (n < 0) n = 0;
    if (n + (int)len >= (int)sizeof(tmp)) return 0;
    memcpy(tmp + n, buf, len);
    tmp[n + len] = 0;
    fs::write(h->name, tmp);
    if (written) *written = len;
    h->size = n + (int)len;
    return 1;
}

extern "C" __attribute__((ms_abi)) int CloseHandle(void *handle) {
    winapi::FileHandle *h = (winapi::FileHandle *)handle;
    if (h && h->used) h->used = 0;
    return 1;
}

extern "C" __attribute__((ms_abi)) int DeleteFileA(const char *path) {
    return fs::remove(path) == 0 ? 1 : 0;
}

extern "C" __attribute__((ms_abi)) unsigned GetFileSize(void *handle, unsigned *high) {
    winapi::FileHandle *h = (winapi::FileHandle *)handle;
    if (high) *high = 0;
    return (h && h->used) ? (unsigned)h->size : 0;
}
