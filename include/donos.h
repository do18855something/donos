// DONOS - 最小化单内核命令行系统
// 目标: x86_64 (Multiboot1 + QEMU -kernel) / arm64 (QEMU virt -kernel)
// 设计: 进入系统后屏幕纯黑, 只有一个闪烁光标, 直接接受命令。
#pragma once
#include <stdint.h>
#include <stddef.h>

#define DONOS_NAME    "DONOS"
#define DONOS_VERSION "0.7.0"
#define DONOS_BUILD   __DATE__ " " __TIME__

// 颜色属性: 高 4 位=前景, 低 4 位=背景 (与 VGA 文本模式一致)
#define ATTR_FG_BLACK   0x0
#define ATTR_FG_WHITE   0x7
#define ATTR_FG_GRAY    0x7
#define ATTR_FG_DGRAY   0x8
#define ATTR_FG_RED     0xC
#define ATTR_FG_GREEN   0xA
#define ATTR_FG_CYAN    0xB
#define ATTR_FG_YELLOW  0xE
#define ATTR_FG_BLUE    0x9
#define ATTR_FG_MAGENTA 0xD
// VGA 属性字节: 低 4 位 = 前景色, 高 4 位 = 背景色
#define ATTR(fg, bg)    ((((bg) & 0x0F) << 4) | ((fg) & 0x0F))
#define ATTR_DEFAULT    ATTR(ATTR_FG_GRAY, ATTR_FG_BLACK)

// 输入: 0 = 无按键, >0 = ASCII, <0 = 特殊键
enum {
    KEY_NONE = 0,
    KEY_UP    = -1,
    KEY_DOWN  = -2,
    KEY_LEFT  = -3,
    KEY_RIGHT = -4,
    KEY_HOME  = -5,
    KEY_END   = -6,
    KEY_DEL   = -7,
    KEY_PGUP  = -8,
    KEY_PGDN  = -9,
    KEY_F1    = -10,
    KEY_TAB   = 9,
};

// kmain 写入的引导信息 (x86: multiboot info 指针; arm64: DTB 指针)
extern "C" uint64_t donos_boot_info;

// 平台层 (每个架构各实现一份)
extern "C" {
void     plat_init();
const char *plat_name();
int      plat_cols();
int      plat_rows();
void     plat_clear(uint8_t attr);
void     plat_tty_putc(char c);        // 串口镜像输出 (调试/远程)
int      plat_is_terminal();           // 1 = 串口终端模式 (没有图形 framebuffer)
void     plat_rewrite_line(int x, int y, const char *text);  // 终端模式整行重写
void     plat_cell(int x, int y, char ch, uint8_t attr);
void     plat_flush();                 // 全屏重绘 (framebuffer)
void     plat_cursor(int x, int y, int visible);
void     plat_blink(int x, int y, int visible);   // 光标闪烁帧 (500ms 一次)
int      plat_getkey();                // 非阻塞取键
uint64_t plat_millis();                // 单调毫秒
uint64_t plat_mem_bytes();             // 物理内存总量
void     plat_reboot();
void     plat_poweroff();
void     plat_sleep_ms(uint32_t ms);
void    *memset(void *d, int c, size_t n);
void    *memcpy(void *d, const void *s, size_t n);
void    *memmove(void *d, const void *s, size_t n);
}

// kernel/string.cpp
size_t   kstrlen(const char *s);
int      kstrcmp(const char *a, const char *b);
int      kstrncmp(const char *a, const char *b, size_t n);
char    *kstrcpy(char *d, const char *s);
char    *kstrncpy(char *d, const char *s, size_t n);
int      katoi(const char *s);

// kernel/console.cpp
namespace con {
void init();
void clear();
void set_attr(uint8_t attr);
uint8_t attr();
void putc(char c);
void puts(const char *s);
void printf(const char *fmt, ...);   // 支持 %s %d %u %x %c %llu %%
void backspace();
int  cols();
int  rows();
void place_cursor(int x, int y);     // 逻辑光标定位 (不刷新)
void rewrite_line(int x, int y, const char *text, int maxlen);  // 重画一行 (不进入日志)
int  cursor_x();
int  cursor_y();
void blink_tick();                   // 由主循环调用, 处理闪烁
void set_blink(int on);              // 0=常亮 1=闪烁
int  blink_enabled();
}

// arch/arm64/fb.cpp (ramfb framebuffer)
namespace fb {
void     init(int w, int h);
int      width();
int      height();
uint32_t *pixels();
void     flush(int x, int y, int w, int h);
}

// kernel/usb.cpp (EHCI / XHCI 控制器)
namespace usb {
bool     init();
int      ehci_count();
int      xhci_count();
int      xhci_ports();
uint32_t xhci_mmio();
int      xhci_port_connected(int port);
}

// kernel/com.cpp (COM+ 桩)
namespace com {
bool init();
void *create_instance(const char *name);
int  objects();
}

// kernel/registry.cpp (Windows 风格注册表)
namespace registry {
void init();
int  set(const char *key, const char *val);
int  get(const char *key, char *out, int max);
int  del(const char *key);
void dump();
int  count();
}

// kernel/win10.cpp (Windows 10 兼容层图形外壳)
namespace win10 {
void desktop();
void run();
}

// kernel/linux_compat.cpp (Linux 风格基础设施)
namespace linux_compat {
struct list_head;
void list_init(struct list_head *h);
void list_add(struct list_head *n, struct list_head *head);
void list_add_tail(struct list_head *n, struct list_head *head);
void list_del(struct list_head *e);
int  list_empty(const struct list_head *h);
int  list_count(const struct list_head *h);
uint32_t crc32(uint32_t seed, const uint8_t *p, int len);
int  strscpy(char *dst, const char *src, int count);
void memzero_explicit(void *s, int count);
unsigned long simple_strtoul(const char *cp, char **endp, unsigned base);
void hash_init();
uint32_t hash_str(const char *s);
int  hash_bucket(const char *s);
}

// kernel/xhci.cpp (USB 3.0 命令环)
namespace xhci {
bool init();
bool ok();
int  ports();
}

// kernel/vga13.cpp (VGA 模式 13h 图形)
namespace vga13 {
void set_mode13();
void set_text_mode();
int  width();
int  height();
void clear(uint8_t c);
void put(int x, int y, uint8_t c);
void line(int x0, int y0, int x1, int y1, uint8_t c);
void rect_fill(int x, int y, int w, int h, uint8_t c);
void flush();
int  active();
}

// kernel/game3d.cpp (文本模式 3D 演示)
namespace game3d {
void run();
}

// kernel/gui.cpp (安卓 12 风格桌面)
namespace gui {
void draw_desktop();
void boot();
}

// kernel/guiloader.cpp (GUI 引导菜单)
namespace guiloader {
void     run();
int      cd_present();
uint8_t  cd_drive();
}

// kernel/cpu.cpp (CPUID 识别与特性)
namespace cpu {
void     init();
const char *vendor();
const char *brand();
uint32_t family();
uint32_t model();
uint32_t stepping();
uint32_t logical();
int      has_long_mode();
int      has_pse();
int      has_nx();
int      has_apic();
int      has_pae();
bool     is_intel();
bool     is_i5();
}

// 字符串辅助
const char *kstrstr(const char *hay, const char *needle);

// kernel/e1000.cpp (Intel 82540EM 网卡)
namespace e1000 {
bool     init();
bool     present();
const uint8_t *mac();
bool     send(const void *data, uint16_t len);
int      recv(void *buf, int max);
}

// kernel/crypto.cpp (SHA-256 / HMAC / HKDF / AES-GCM / X25519)
namespace crypto {
void sha256(const void *data, int len, uint8_t out[32]);
void hmac_sha256(const uint8_t *key, int klen, const uint8_t *msg, int mlen, uint8_t out[32]);
void hkdf_extract(const uint8_t *salt, int slen, const uint8_t *ikm, int ilen, uint8_t out[32]);
void hkdf_expand(const uint8_t *prk, const uint8_t *info, int ilen, uint8_t *out, int olen);
}

// kernel/net.cpp (ARP / IP / UDP / DHCP)
namespace net {
bool     init();
bool     ok();
uint32_t my_ip();
uint32_t gateway();
uint32_t netmask();
uint32_t dns();
const uint8_t *gw_mac();
uint32_t dns_resolve(const char *name, int timeout_ms);
bool     tcp_connect(uint32_t dst, uint16_t dport, int timeout_ms);
bool     tcp_send_data(uint32_t dst, uint16_t dport, const void *data, int len);
int      tcp_recv_data(void *buf, int max, int timeout_ms);
}

// kernel/pci.cpp
namespace pci {
uint32_t read32(uint8_t bus, uint8_t dev, uint8_t fn, uint8_t off);
uint16_t read16(uint8_t bus, uint8_t dev, uint8_t fn, uint8_t off);
uint8_t  read8(uint8_t bus, uint8_t dev, uint8_t fn, uint8_t off);
void     write32(uint8_t bus, uint8_t dev, uint8_t fn, uint8_t off, uint32_t v);
int      find_class(uint8_t base_class, uint8_t subclass, uint8_t prog_if,
                    uint8_t *bus_out, uint8_t *dev_out, uint8_t *fn_out);
void     enable_device(uint8_t bus, uint8_t dev, uint8_t fn);
uint32_t bar(uint8_t bus, uint8_t dev, uint8_t fn, int idx);
}

// kernel/ahci.cpp (SATA / M.2 SATA)
namespace ahci {
bool     init();
uint64_t sectors();
bool     read(uint64_t lba, uint8_t count, void *buf);
bool     write(uint64_t lba, uint8_t count, const void *buf);
}

// kernel/nvme.cpp (NVMe / M.2 NVMe)
namespace nvme {
bool     init();
uint64_t sectors();
bool     read(uint64_t lba, uint8_t count, void *buf);
bool     write(uint64_t lba, uint8_t count, const void *buf);
}

// kernel/ata.cpp  (ATA PIO 磁盘, blk 的第一个后端)
namespace ata {
bool     init();
bool     present();
uint64_t sectors();
bool     read(uint64_t lba, uint8_t count, void *buf);
bool     write(uint64_t lba, uint8_t count, const void *buf);
const char *driver();
bool     cd_present();
}

// kernel/donfs.cpp  (DONFS: 4 KiB 块, 32-bit 块号, 单分区最高 16 TiB)
namespace donfs {
int  file_blocks_impl(const char *name, uint32_t *out, int max);
bool     mount(uint64_t part_lba, uint64_t part_sectors);
bool     mount_at(uint64_t part_lba, uint64_t part_sectors, uint32_t super_off);
bool     format(uint64_t part_lba, uint64_t part_sectors, const char *label);
bool     mounted();
uint64_t part_lba();
uint64_t part_sectors();
const char *label();
uint32_t total_blocks();
uint32_t free_blocks();
int      list(char names[][32], int max);
int      size(const char *name);
int      read(const char *name, char *out, int max);
int      write(const char *name, const char *data);
int      write_len(const char *name, const uint8_t *data, uint32_t len);
int      remove(const char *name);
int      clear_all();
}

// kernel/exfat.cpp (exFAT 只读, 数据分区)
namespace exfat {
bool     mount(uint64_t part_lba, uint64_t part_sectors);
bool     mounted();
const char *label();
uint32_t total_blocks();
int      list(char names[][32], int max);
int      size(const char *name);
int      read(const char *name, char *out, int max);
}

// kernel/ext2.cpp  (ext2 / ext4 兼容)
namespace ext2 {
bool     mount(uint64_t part_lba, uint64_t part_sectors);
bool     format(uint64_t part_lba, uint64_t part_sectors, const char *label, int ext4);
bool     mounted();
const char *label();
uint32_t total_blocks();
uint32_t free_blocks();
int      list(char names[][32], int max);
int      size(const char *name);
int      read(const char *name, char *out, int max);
int      write(const char *name, const char *data);
int      write_len(const char *name, const uint8_t *data, uint32_t len);
int      remove(const char *name);
int      clear_all();
}

// kernel/win32.cpp (最小 Win32 API 子集)
namespace win32 {
void *resolve(const char *name);
}

// kernel/pe.cpp  (Windows PE/EXE 加载器)
namespace pe {
int  run(const char *name, char *out, int max);   // 返回 0 成功, 负数失败
}

// kernel/part.cpp  (MBR / GPT 分区表)
namespace part {
struct Entry { char name[16]; uint64_t lba; uint64_t sectors; uint8_t type; };
int  scan(Entry *out, int max);      // 返回分区数; type: 1=system 2=donfs 3=other
int  find_first(uint8_t type, uint64_t *lba, uint64_t *sectors);
bool gpt();                          // 1 = GPT, 0 = MBR
}

// kernel/installer.cpp
namespace installer {
void run();                          // 从 CD 安装到第一块硬盘
}

// kernel/fs.cpp  (DONOS 的"当前文件夹": DONFS 优先, 否则内存文件系统)
namespace fs {
void init();
int  list(char names[][32], int max);       // 返回文件数
int  size(const char *name);                // 字节数, -1 表示不存在
int  file_blocks(const char *name, uint32_t *out, int max);  // 前 N 个块号
int  write(const char *name, const char *data);
int  read(const char *name, char *out, int max);
int  remove(const char *name);
int  clear_all();                           // 删除当前文件夹全部内容
int  count();
}

// kernel/log.cpp  (会话日志, catch 命令抓取)
namespace log {
void init();
void add(const char *line);
int  count();                               // 可抓取行数
int  total();                               // 累计行数
const char *line(int i);                    // 1..count
void clear();
void set_capture(bool on);
bool capturing();
}

// kernel/shell.cpp
namespace shell {
void init();
void prompt();
void feed(int key);      // 喂入一个按键
void run_line(const char *line);
}

// kernel/boot_mech.cpp (引导机制集合)
namespace boot_mech {
struct Report {
    int steps, crc_ok, a20;
    uint32_t boot_count;
    int safe_mode, healthy_parts, part_total, kernels;
    char cfg[96];
};
void run(part::Entry *e, int n, uint64_t boot_lba, uint64_t gui_lba, uint64_t gui_secs, uint64_t log_lba);
const Report &report();
}
// kernel/boot_mech2.cpp (DONOS 原创引导机制)
namespace boot_mech2 {
struct Result { int fp_ok; uint32_t gen; int services; };
void run(part::Entry *e, int n, uint64_t cache_lba, const char *services);
const Result &result();
}



// ---- kernel/dmount.cpp: 镜像挂载 / DXE 程序 / DOSH 脚本 ----
namespace dmount {
bool     open(const char *name);
void     close();
bool     mounted();
const char *name();
uint64_t sectors();
bool     read(uint64_t lba, int count, void *buf);
void     info();
}
namespace dxe  { int run(const char *name); }
namespace dosh { int run(const char *name); }
