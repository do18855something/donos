// DONOS 的 Linux 内核风格基础设施 (引入 Linux 的部分数据结构与算法, 非完整内核)
// 参考: include/linux/list.h, lib/crc32.c, lib/string.c 的经典实现
#include "donos.h"

namespace linux_compat {

// ---------------- 双向链表 (Linux list_head) ----------------
struct list_head {
    struct list_head *next, *prev;
};

#define offsetof_of(t, m) ((unsigned long)&((t *)0)->m)
#define container_of(ptr, type, member) \
    ((type *)((char *)(ptr) - offsetof_of(type, member)))

void list_init(struct list_head *h) { h->next = h->prev = h; }

void list_add(struct list_head *n, struct list_head *head) {
    n->next = head->next;
    n->prev = head;
    head->next->prev = n;
    head->next = n;
}

void list_add_tail(struct list_head *n, struct list_head *head) {
    n->prev = head->prev;
    n->next = head;
    head->prev->next = n;
    head->prev = n;
}

void list_del(struct list_head *e) {
    e->prev->next = e->next;
    e->next->prev = e->prev;
    e->next = e->prev = 0;
}

int list_empty(const struct list_head *h) { return h->next == h; }

int list_count(const struct list_head *h) {
    int n = 0;
    for (const struct list_head *p = h->next; p != h; p = p->next) n++;
    return n;
}

// ---------------- CRC32 (Linux lib/crc32.c 的反射多项式 0xEDB88320) ----------------
static uint32_t g_crc_table[256];
static int g_crc_ready = 0;

static void crc_build() {
    for (uint32_t i = 0; i < 256; i++) {
        uint32_t c = i;
        for (int k = 0; k < 8; k++) c = (c & 1) ? (0xEDB88320u ^ (c >> 1)) : (c >> 1);
        g_crc_table[i] = c;
    }
    g_crc_ready = 1;
}

uint32_t crc32(uint32_t seed, const uint8_t *p, int len) {
    if (!g_crc_ready) crc_build();
    uint32_t c = seed ^ 0xFFFFFFFFu;
    while (len--) c = g_crc_table[(c ^ *p++) & 0xFF] ^ (c >> 8);
    return c ^ 0xFFFFFFFFu;
}

// ---------------- Linux 风格字符串函数 ----------------
// strscpy: 保证 NUL 结尾并返回实际拷贝长度 (Linux 5.3+)
int strscpy(char *dst, const char *src, int count) {
    int i = 0;
    if (count <= 0) return -22;         // -EINVAL
    while (i < count - 1 && src[i]) { dst[i] = src[i]; i++; }
    dst[i] = 0;
    return i;
}

// memzero_explicit: 不会被编译器优化掉的安全清零
void memzero_explicit(void *s, int count) {
    volatile uint8_t *p = (volatile uint8_t *)s;
    while (count--) *p++ = 0;
}

// simple_strtoul: Linux lib/vsprintf.c 的十进制解析
unsigned long simple_strtoul(const char *cp, char **endp, unsigned base) {
    unsigned long result = 0;
    if (!base) base = 10;
    for (;; cp++) {
        unsigned int c = (unsigned char)*cp;
        if (c >= '0' && c <= '9') c -= '0';
        else if (c >= 'a' && c <= 'f') c = c - 'a' + 10;
        else if (c >= 'A' && c <= 'F') c = c - 'A' + 10;
        else break;
        if (c >= base) break;
        result = result * base + c;
    }
    if (endp) *endp = (char *)cp;
    return result;
}

// ---------------- 简单哈希表 (Linux hlist) ----------------
#define HSIZE 32
static struct list_head g_hash[HSIZE];
static int g_hash_ready = 0;

void hash_init() {
    for (int i = 0; i < HSIZE; i++) list_init(&g_hash[i]);
    g_hash_ready = 1;
}

uint32_t hash_str(const char *s) {
    uint32_t h = 5381;
    while (*s) h = h * 33 + (uint8_t)*s++;
    return h;
}

int hash_bucket(const char *s) {
    if (!g_hash_ready) hash_init();
    return (int)(hash_str(s) % HSIZE);
}

} // namespace linux_compat
