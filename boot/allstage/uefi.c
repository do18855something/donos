// all-stage 引导器 · UEFI 后端 (PE32+ EFI Application)
// 1. 通过 Simple File System Protocol 读 \KERNEL.BIN 到 0x20000
// 2. ExitBootServices
// 3. 切到 32 位保护模式, 跳 0x20000 (_start32)
typedef unsigned long long u64;
typedef unsigned int u32;
typedef unsigned short u16;
typedef unsigned char u8;
typedef unsigned short char16;

typedef struct { u32 a; u16 b, c; u8 d[8]; } Guid;

static Guid SFSP_GUID = { 0x964e5b22, 0x6459, 0x11d2,
                          { 0x8e, 0x39, 0x00, 0xa0, 0xc9, 0x69, 0x72, 0x3b } };

#define BS_OFF 96
typedef u64 (__attribute__((ms_abi)) *fn_locate)(u64, Guid *, void *, u64 *, void **);
typedef u64 (__attribute__((ms_abi)) *fn_handle)(void *, Guid *, void **);
typedef u64 (__attribute__((ms_abi)) *fn2)(void *, void **);
typedef u64 (__attribute__((ms_abi)) *fn_open)(void *, void **, char16 *, u64, u64);
typedef u64 (__attribute__((ms_abi)) *fn_read)(void *, u64 *, void *);

static void *get_fn(void *base, u32 off) { return *(void **)((char *)base + off); }

// ---- 32 位保护模式切换 ----
#pragma pack(push, 1)
struct GdtDesc { u16 limit; u64 base; } __attribute__((packed));
struct GdtEnt  { u16 limit_low; u16 base_low; u8 base_mid; u8 access; u8 gran; u8 base_high; } __attribute__((packed));
struct Dap { u16 size; u16 count; u16 off; u16 seg; u64 lba; } __attribute__((packed));
#pragma pack(pop)

static struct GdtEnt g_gdt[3] = {
    { 0, 0, 0, 0, 0, 0 },
    { 0xFFFF, 0, 0, 0x9A, 0xAF, 0 },   // 64-bit code, base 0
    { 0xFFFF, 0, 0, 0x92, 0xCF, 0 },   // data
};



static inline void outb(u16 p, u8 v) { asm volatile("outb %0, %1" ::"a"(v), "Nd"(p)); }
static void serial_init(void) {
    outb(0x3F8 + 1, 0x00);
    outb(0x3F8 + 3, 0x80);
    outb(0x3F8 + 0, 0x01);
    outb(0x3F8 + 1, 0x00);
    outb(0x3F8 + 3, 0x03);
    outb(0x3F8 + 2, 0xC7);
    outb(0x3F8 + 4, 0x0B);
}
static void sputc(char c) { outb(0x3F8, (u8)c); }
static void sputs(const char *s) { while (*s) sputc(*s++); }
static inline void outw(u16 p, u16 v) { asm volatile("outw %0, %1" ::"a"(v),"Nd"(p)); }
static inline u8 inb(u16 p) { u8 v; asm volatile("inb %1, %0":"=a"(v):"Nd"(p)); return v; }

/* 把 VGA 切回 80x25 文本模式 (mode 3), UEFI 的 GOP 图形模式退出 */
static void vga_text_mode(void) {
    static const u8 crtc[25] = {
        0x5F,0x4F,0x50,0x82,0x55,0x81,0xBF,0x1F,
        0x00,0x4F,0x0D,0x0E,0x00,0x00,0x00,0x00,
        0x9C,0x8E,0x8F,0x28,0x40,0x96,0xB9,0xA3,0xFF
    };
    /* 先关掉 bochs/QEMU 的 VBE 线性帧缓冲, 否则还在 GOP 图形模式 */
    outw(0x01CE, 0x0004);              /* VBE_DISPI_INDEX_ENABLE */
    outw(0x01CF, 0x0000);              /* 禁用 */
    outb(0x3C2, 0x67);                 /* 通用: 25kHz, 彩色 */
    outb(0x3C4, 0x00); outb(0x3C5, 0x03);
    outb(0x3C4, 0x01); outb(0x3C5, 0x00);
    outb(0x3C4, 0x02); outb(0x3C5, 0x03);
    outb(0x3C4, 0x03); outb(0x3C5, 0x00);
    outb(0x3C4, 0x04); outb(0x3C5, 0x02);
    outb(0x3D4, 0x11); outb(0x3D5, (u8)(inb(0x3D5) & 0x7F));   /* 解锁 CRTC */
    for (int i = 0; i < 25; i++) { outb(0x3D4, (u8)i); outb(0x3D5, crtc[i]); }
    outb(0x3D4, 0x11); outb(0x3D5, 0x0E);                     /* 重新加锁 */
    outb(0x3DA, 0x00);
    outb(0x3C0, 0x30);                 /* 属性控制器: 允许显示 */
    /* 清 80x25 文本区 */
    volatile u16 *vga = (volatile u16 *)0xB8000;
    for (int i = 0; i < 80 * 25; i++) vga[i] = 0x0720;
    /* 光标复位 */
    outb(0x3D4, 0x0F); outb(0x3D5, 0);
    outb(0x3D4, 0x0E); outb(0x3D5, 0);
}



static Guid GOP_GUID = { 0x9042a9de, 0x23dc, 0x4a38,
                         { 0x96, 0xfb, 0x7a, 0xde, 0xd0, 0x80, 0x51, 0x6a } };

/* 把 GOP 帧缓冲信息写到 0x5100 供内核使用:
   [0] magic "GOP1"  [4] fb(u64)  [12] size(u64)  [20] w  [24] h  [28] stride */
static void gop_export(void *bs, void *image, void *st) {
    (void)image;
    typedef u64 (__attribute__((ms_abi)) *fn_lp)(u64, Guid *, void *, u64 *, void **);
    typedef u64 (__attribute__((ms_abi)) *fn_hp)(void *, Guid *, void **);
    fn_lp locate = (fn_lp)(u64)get_fn(bs, 312);
    fn_hp hp = (fn_hp)(u64)get_fn(bs, 152);
    /* 用 SystemTable->ConsoleOut 所在句柄? 简单: 从头遍历所有句柄找 GOP */
    u64 count = 0; void **handles = 0;
    if (locate(2, &GOP_GUID, 0, &count, &handles) != 0 || !count) { *(u32 *)0x5100 = 0; return; }
    void *gop = 0;
    if (hp(handles[0], &GOP_GUID, &gop) != 0 || !gop) { *(u32 *)0x5100 = 0; return; }
    unsigned char *mode = *(unsigned char **)((unsigned char *)gop + 24);   /* Mode */
    if (!mode) { *(u32 *)0x5100 = 0; return; }
    u64 fb   = *(u64 *)(mode + 24);
    u64 fbsz = *(u64 *)(mode + 32);
    void *info = *(void **)(mode + 8);
    u32 w = 0, h = 0, stride = 0;
    if (info) {
        w = *(u32 *)((unsigned char *)info + 4);       /* HorizontalResolution */
        h = *(u32 *)((unsigned char *)info + 8);       /* VerticalResolution   */
        stride = *(u32 *)((unsigned char *)info + 32); /* PixelsPerScanLine    */
    }
    *(u32 *)0x5100 = 0x31504F47u;   /* "GOP1" */
    *(u64 *)0x5108 = fb;
    *(u64 *)0x5110 = fbsz;
    *(u32 *)0x5118 = w;
    *(u32 *)0x511C = h;
    *(u32 *)0x5120 = stride;
}


/* 在屏幕上打一行提示 (ConOut), 用于区分"固件没找到引导器"和"内核没起来" */
static void con_out_line(void *st, const char *ascii) {
    void *con = *(void **)((char *)st + 64);
    if (!con) return;
    typedef u64 (__attribute__((ms_abi)) *fn_out)(void *, unsigned short *);
    fn_out out = (fn_out)(u64)(*(void **)((char *)con + 8));
    if (!out) return;
    static unsigned short buf[96];
    int i = 0;
    while (ascii[i] && i < 90) { buf[i] = (unsigned short)ascii[i]; i++; }
    buf[i++] = '\r'; buf[i++] = '\n'; buf[i] = 0;
    out(con, buf);
}

__attribute__((ms_abi)) u64 efi_main(void *image, void *st) {
    con_out_line(st, "DONOS UEFI loader  all-stage v3.0  path=U (UEFI)");
    serial_init();
    sputs("1");
    void **bs = *(void ***)((char *)st + BS_OFF);

    fn_locate locate = (fn_locate)(u64)get_fn(bs, 312);
    fn_handle handle_protocol = (fn_handle)(u64)get_fn(bs, 152);
    if (!locate || !handle_protocol) { sputs("E-locate"); return 1; }
    sputs("2");

    u64 count = 0;
    void **handles = 0;
    u64 lr = locate(2, &SFSP_GUID, 0, &count, &handles);
    sputs("3");
    if (lr != 0 || !count) {
        return 2;
    }
    void *fs = 0;
    if (handle_protocol(handles[0], &SFSP_GUID, &fs) != 0 || !fs) { sputs("E-handle"); return 3; }
    sputs("4");

    fn2 open_volume = (fn2)(u64)get_fn(fs, 8);
    void *root = 0;
    if (open_volume(fs, &root) != 0 || !root) { sputs("E-vol"); return 4; }
    sputs("5");

    fn_open open = (fn_open)(u64)get_fn(root, 8);
    void *file = 0;
    u64 op = open(root, &file, (char16 *)L"\\KERNEL.BIN", 1, 0);
    if (op != 0 || !file) {
        sputs("E-open");
        return 5;
    }
    sputs("6");
    if (0) {
        return 5;
    }

    fn_read read = (fn_read)(u64)get_fn(file, 32);
    typedef u64 (__attribute__((ms_abi)) *fn_alloc)(u64, u64, void **);
    fn_alloc alloc = (fn_alloc)(u64)get_fn(bs, 64);
    void *kbuf = 0;
    u64 alloc_size = 256 * 1024;         /* 小缓冲: 只放 GDT/trampoline */
    if (alloc(0, alloc_size, &kbuf) != 0 || !kbuf) { sputs("E-alloc"); return 7; }
    sputs("A");
    /* 内嵌内核: 直接从 PE 数据段拷到 0x20000 */
    {
        unsigned long ksrc_v = 0, kend_v = 0;
        asm volatile("leaq _binary__tmp_kernflat_bin_start(%%rip), %0" : "=r"(ksrc_v));
        asm volatile("leaq _binary__tmp_kernflat_bin_end(%%rip), %0" : "=r"(kend_v));
        unsigned long klen = kend_v - ksrc_v;
        const unsigned char *ksrc = (const unsigned char *)ksrc_v;
        unsigned char *kdst = (unsigned char *)0x20000UL;
        for (unsigned long i = 0; i < klen; i++) kdst[i] = ksrc[i];
        const char *hex = "0123456789abcdef";
        sputs("K");
        for (int k = 28; k >= 0; k -= 4) sputc(hex[(klen >> k) & 0xF]);
        sputc(hex[(kdst[0] >> 4) & 0xF]); sputc(hex[kdst[0] & 0xF]);
    }
    /* 不调 ExitBootServices: 内核只用端口和自有内存, 跳过它避开所有内存回收问题.
       把 GDT 和 trampoline 放进 kbuf (AllocatePool 内存), 再跳过去. */
    {
        unsigned long base = (unsigned long)kbuf;
        unsigned long gdt_dst = base + 0x20000;
        struct GdtEnt *g = (struct GdtEnt *)gdt_dst;
        g[0] = g_gdt[0]; g[1] = g_gdt[1]; g[2] = g_gdt[2];
        struct GdtDesc *gd2 = (struct GdtDesc *)(base + 0x21000);
        gd2->limit = sizeof(g_gdt) - 1;
        gd2->base = (u64)gdt_dst;
        /* trampoline: lgdt (%rdx); pushq $0x8; pushq %rsi; retfq */
        static const unsigned char TRAMP[] = {
            0x48, 0xb8, 0x13, 0x01, 0x02, 0x00, 0x00, 0x00, 0x00, 0x00, /* movabs $0x20113, %rax */
            0xff, 0xe0                                                   /* jmp *%rax */
        };
        unsigned char *stub_dst = (unsigned char *)(base + 0x22000);
        for (unsigned i = 0; i < sizeof(TRAMP); i++) stub_dst[i] = TRAMP[i];
        unsigned long stub_addr  = (unsigned long)stub_dst;
        unsigned long gdt_addr   = (unsigned long)gd2;
        unsigned long entry_addr = 0x20113;         /* _start64_nobss (绝对地址) */
        gop_export(bs, image, st);
        sputs("7-jump\n");
        asm volatile(
            "mov %0, %%rdx\n"
            "mov %1, %%rsi\n"
            "jmp *%2\n"
            :: "r"(gdt_addr), "r"(entry_addr), "r"(stub_addr)
            : "rdx", "rsi", "memory");
    }
    return 0;
}
