// DONOS CPU 识别与特性适配 (CPUID)
// 重点覆盖 Intel Core i5 系列, 含笔记本 U 版 (低功耗移动版)
#include "donos.h"

namespace cpu {

static char g_vendor[16];
static char g_brand[52];
static uint32_t g_family, g_model, g_stepping;
static uint32_t g_logical;
static int g_lm = 0, g_pse = 0, g_nx = 0, g_apic = 0, g_pae = 0;

#if defined(__x86_64__)
static inline void cpuid(uint32_t leaf, uint32_t sub, uint32_t *a, uint32_t *b,
                         uint32_t *c, uint32_t *d) {
    asm volatile("cpuid" : "=a"(*a), "=b"(*b), "=c"(*c), "=d"(*d)
                 : "a"(leaf), "c"(sub));
}

void init() {
    uint32_t a, b, c, d;
    cpuid(0, 0, &a, &b, &c, &d);
    memcpy(g_vendor + 0, &b, 4);
    memcpy(g_vendor + 4, &d, 4);
    memcpy(g_vendor + 8, &c, 4);
    g_vendor[12] = 0;

    cpuid(1, 0, &a, &b, &c, &d);
    g_stepping = a & 0xF;
    g_model = (a >> 4) & 0xF;
    g_family = (a >> 8) & 0xF;
    if (g_family == 0xF) g_family += (a >> 20) & 0xFF;
    if (g_family == 0xF || g_family == 6) g_model += ((a >> 16) & 0xF) << 4;
    g_logical = (b >> 16) & 0xFF;
    if (!g_logical) g_logical = 1;

    g_apic = (d >> 9) & 1;
    g_pse = (d >> 3) & 1;

    cpuid(0x80000000, 0, &a, &b, &c, &d);
    if (a >= 0x80000004) {
        uint32_t *p = (uint32_t *)g_brand;
        for (uint32_t leaf = 0x80000002; leaf <= 0x80000004; leaf++) {
            cpuid(leaf, 0, &a, &b, &c, &d);
            *p++ = a; *p++ = b; *p++ = c; *p++ = d;
        }
        g_brand[48] = 0;
        // 去掉前导空格
        int i = 0;
        while (g_brand[i] == ' ') i++;
        if (i) memmove(g_brand, g_brand + i, kstrlen(g_brand + i) + 1);
    } else {
        kstrcpy(g_brand, "unknown x86 CPU");
    }

    cpuid(0x80000001, 0, &a, &b, &c, &d);
    g_lm = (d >> 29) & 1;
    g_nx = (d >> 20) & 1;
    g_pae = (d >> 6) & 1;
}
#else
void init() {
    kstrcpy(g_vendor, "ARM");
    kstrcpy(g_brand, "ARM64 CPU");
    g_logical = 1;
}
#endif

const char *vendor() { return g_vendor; }
const char *brand() { return g_brand; }
uint32_t family() { return g_family; }
uint32_t model() { return g_model; }
uint32_t stepping() { return g_stepping; }
uint32_t logical() { return g_logical; }
int has_long_mode() { return g_lm; }
int has_pse() { return g_pse; }
int has_nx() { return g_nx; }
int has_apic() { return g_apic; }
int has_pae() { return g_pae; }

bool is_intel() { return kstrncmp(g_vendor, "GenuineIntel", 12) == 0; }
bool is_i5() { return kstrstr(g_brand, "i5") != 0; }   // 品牌串里含 i5

} // namespace cpu
