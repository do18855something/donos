// DONOS COM+ 最小桩: IUnknown + CoInitialize + 伪对象工厂
// 只提供接口骨架, 让依赖 COM 的程序能通过 CoCreateInstance 拿到对象。
#include "donos.h"

namespace com {

struct IUnknown {
    void *vtbl;
    int refs;
};

// 三个标准方法的伪实现
static int _qi(void *self, const void *iid, void **out) { (void)self; if (out) *out = self; return 0; }
static int _addref(void *self) { ((IUnknown *)self)->refs++; return ((IUnknown *)self)->refs; }
static int _release(void *self) { ((IUnknown *)self)->refs--; return ((IUnknown *)self)->refs; }

static void *g_vtbl[3] = { (void *)_qi, (void *)_addref, (void *)_release };
static IUnknown g_objs[8];
static int g_obj_count = 0;

bool init() { g_obj_count = 0; return true; }

void *create_instance(const char *name) {
    if (g_obj_count >= 8) return 0;
    IUnknown *o = &g_objs[g_obj_count++];
    o->vtbl = g_vtbl;
    o->refs = 1;
    (void)name;
    return o;
}

int objects() { return g_obj_count; }

} // namespace com

// ---- Win32 注册表 API (ms_abi) ----
extern "C" __attribute__((ms_abi)) int RegOpenKeyExA(void *hkey, const char *sub, unsigned opts,
                                                     unsigned access, void **out) {
    (void)hkey; (void)opts; (void)access;
    if (out) *out = (void *)sub;      // 用路径指针当句柄
    return 0;
}

extern "C" __attribute__((ms_abi)) int RegQueryValueExA(void *hkey, const char *name, unsigned *type,
                                                        unsigned *sz, void *data, unsigned *outsz) {
    const char *key = (const char *)hkey;
    char full[160];
    int n = 0;
    while (*key && n < 120) full[n++] = *key++;
    if (name) { full[n++] = '\\'; while (*name && n < 150) full[n++] = *name++; }
    full[n] = 0;
    char val[128];
    if (registry::get(full, val, sizeof(val)) != 0) return 2;   // ERROR_FILE_NOT_FOUND
    int len = (int)kstrlen(val) + 1;
    if (sz) *sz = (unsigned)len;
    if (outsz) *outsz = (unsigned)len;
    if (type) *type = 1;
    if (data) memcpy(data, val, (unsigned)len);
    return 0;
}

extern "C" __attribute__((ms_abi)) int RegSetValueExA(void *hkey, const char *name, unsigned reserved,
                                                      unsigned type, const void *data, unsigned len) {
    (void)reserved; (void)type;
    const char *key = (const char *)hkey;
    char full[160];
    int n = 0;
    while (*key && n < 120) full[n++] = *key++;
    if (name) { full[n++] = '\\'; while (*name && n < 150) full[n++] = *name++; }
    full[n] = 0;
    char val[128];
    unsigned m = len < sizeof(val) - 1 ? len : sizeof(val) - 1;
    memcpy(val, data, m);
    val[m] = 0;
    return registry::set(full, val) == 0 ? 0 : 5;
}

extern "C" __attribute__((ms_abi)) int CoInitialize(void *reserved) { (void)reserved; com::init(); return 0; }
extern "C" __attribute__((ms_abi)) void CoUninitialize(void) {}
