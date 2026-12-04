#include "donos.h"

// DONOS shell —— 只支持三条命令:
//   dir    列出当前文件夹所有内容
//   del    删除当前文件夹内容 (可指定删除什么)
//   catch  抓取当前日志
// 界面: 纯黑屏幕, 一个闪烁光标, 直接输入命令。

namespace shell {

static const int LINE_MAX = 200;
static const int HIST_MAX = 32;
static const char *PROMPT = "donos> ";

static char g_line[LINE_MAX];
static int  g_len = 0;
static int  g_cur = 0;
static int  g_prompt_row = 0;
static int  g_prompt_col = 0;
static char g_hist[HIST_MAX][LINE_MAX];
static int  g_hist_count = 0;
static int  g_hist_pos = 0;
static int  g_ready = 0;

// ------------------------------------------------------------------ 历史
static void hist_add(const char *line) {
    if (!*line) return;
    if (g_hist_count > 0 && kstrcmp(g_hist[(g_hist_count - 1) % HIST_MAX], line) == 0) return;
    kstrncpy(g_hist[g_hist_count % HIST_MAX], line, LINE_MAX - 1);
    g_hist_count++;
}

static const char *hist_get(int back) {
    if (back <= 0 || back > g_hist_count || back > HIST_MAX) return 0;
    return g_hist[(g_hist_count - back) % HIST_MAX];
}

// ------------------------------------------------------------------ 行编辑

static void redraw_line();
void prompt();

static const char *g_cmds[] = {
    "dir", "del", "catch", "install", "format", "start", "run", "help", "clear",
    "echo", "cat", "ls", "touch", "cp", "mv", "df", "free", "uname", "mount",
    "stat", "hexdump", "head", "tail", "wc", "date", "uptime", "pwd", "whoami",
    "reboot", "poweroff", "history", "loader"
};
#define NCMDS ((int)(sizeof(g_cmds) / sizeof(g_cmds[0])))

static void tab_complete() {
    if (g_cur == 0) return;
    int start = g_cur;
    while (start > 0 && g_line[start - 1] != ' ') start--;
    int len = g_cur - start;
    if (len == 0) return;

    int has_space = 0;
    for (int i = 0; i < start; i++) if (g_line[i] == ' ') has_space = 1;

    const char *match = 0;
    int count = 0;
    if (!has_space) {
        for (int i = 0; i < NCMDS; i++)
            if (kstrncmp(g_cmds[i], g_line + start, len) == 0) { match = g_cmds[i]; count++; }
    } else {
        static char names[32][32];
        int n = fs::list(names, 32);
        for (int i = 0; i < n; i++)
            if (kstrncmp(names[i], g_line + start, len) == 0) { match = names[i]; count++; }
    }

    if (count == 1) {
        kstrcpy(g_line + start, match);
        g_len = g_cur = start + (int)kstrlen(match);
        redraw_line();
    } else if (count > 1) {
        con::putc('\n');
        for (int i = 0; i < count; i++) {
            /* 简单列出所有匹配 */
        }
        for (int i = 0; i < NCMDS; i++)
            if (kstrncmp(g_cmds[i], g_line + start, len) == 0)
                con::printf("  %s", g_cmds[i]);
        con::putc('\n');
        prompt();
        redraw_line();
    }
}

static void redraw_line() {
    int avail = con::cols() - g_prompt_col;
    if (avail < 2) avail = 2;
    char buf[LINE_MAX + 8];
    int n = 0;
    const char *p = PROMPT;
    while (*p) buf[n++] = *p++;
    for (int i = 0; i < g_len && n < (int)sizeof(buf) - 1; i++) buf[n++] = g_line[i];
    buf[n] = 0;
    con::rewrite_line(0, g_prompt_row, buf, n);
    int cx = g_cur < avail - 1 ? g_cur : avail - 1;
    con::place_cursor(g_prompt_col + cx, g_prompt_row);
}

static void insert_char(char c) {
    if (g_len >= LINE_MAX - 1) return;
    for (int i = g_len; i > g_cur; i--) g_line[i] = g_line[i - 1];
    g_line[g_cur] = c;
    g_len++; g_cur++;
    g_line[g_len] = 0;
    redraw_line();
}

static void delete_back() {
    if (g_cur <= 0) return;
    for (int i = g_cur - 1; i < g_len - 1; i++) g_line[i] = g_line[i + 1];
    g_cur--; g_len--; g_line[g_len] = 0;
    redraw_line();
}

static void delete_forward() {
    if (g_cur >= g_len) return;
    for (int i = g_cur; i < g_len - 1; i++) g_line[i] = g_line[i + 1];
    g_len--; g_line[g_len] = 0;
    redraw_line();
}

static void load_hist(int back) {
    const char *h = hist_get(back);
    if (!h) return;
    kstrncpy(g_line, h, LINE_MAX - 1);
    g_len = (int)kstrlen(g_line);
    g_cur = g_len;
    redraw_line();
}

// ------------------------------------------------------------------ 命令实现
static int split(char *line, char *argv[], int max) {
    int argc = 0;
    char *p = line;
    while (*p && argc < max) {
        while (*p == ' ' || *p == '\t') p++;
        if (!*p) break;
        argv[argc++] = p;
        while (*p && *p != ' ' && *p != '\t') p++;
        if (*p) *p++ = 0;
    }
    return argc;
}

// dir: 列出当前文件夹所有内容
static void cmd_dir() {
    char names[16][32];
    int n = fs::list(names, 16);
    if (n == 0) { con::puts("(empty)\n"); return; }
    int total = 0;
    for (int i = 0; i < n; i++) {
        int sz = fs::size(names[i]);
        if (sz < 0) sz = 0;
        total += sz;
        con::printf("  %-20s %6d B\n", names[i], sz);
    }
    con::printf("%d file(s), %d B\n", n, total);
}

// del: 删除当前文件夹内容; del <name...> 删除指定项
static void cmd_del(int argc, char **argv) {
    if (argc < 2) {
        int n = fs::clear_all();
        con::printf("deleted %d item(s) in current folder\n", n);
        return;
    }
    int ok = 0, bad = 0;
    for (int i = 1; i < argc; i++) {
        if (fs::remove(argv[i]) == 0) ok++;
        else { con::printf("del: %s: not found\n", argv[i]); bad++; }
    }
    con::printf("deleted %d item(s)%s\n", ok, bad ? ", some not found" : "");
}

// catch: 抓取当前日志
static void cmd_catch(int argc, char **argv) {
    int n = log::count();
    log::set_capture(false);            // 打印日志本身不写回日志
    if (n == 0) {
        con::puts("(no log)\n");
        log::set_capture(true);
        return;
    }
    if (argc >= 2) {
        // catch <file>: 把日志转存到当前文件夹
        static char blob[1100];
        int w = 0;
        for (int i = 1; i <= n && w < (int)sizeof(blob) - 90; i++) {
            const char *s = log::line(i);
            while (*s && w < (int)sizeof(blob) - 80) blob[w++] = *s++;
            blob[w++] = '\n';
        }
        blob[w] = 0;
        if (fs::write(argv[1], blob) == 0) con::printf("log captured: %d line(s) -> %s\n", n, argv[1]);
        else con::puts("catch: write failed\n");
    } else {
        con::printf("--- log (%d line(s)) ---\n", n);
        for (int i = 1; i <= n; i++) { con::puts(log::line(i)); con::putc('\n'); }
        con::puts("--- end of log ---\n");
    }
    log::set_capture(true);
}


// ---- Linux 风格辅助命令 ----
static int sscanf_ip(const char *s, int *a, int *b, int *c, int *d) {
    int v[4] = {0,0,0,0}, n = 0;
    for (const char *p = s; ; p++) {
        if (*p >= '0' && *p <= '9') v[n] = v[n] * 10 + (*p - '0');
        else if (*p == '.') { if (++n > 3) return 0; }
        else if (*p == 0) break;
        else return 0;
    }
    if (n != 3) return 0;
    *a = v[0]; *b = v[1]; *c = v[2]; *d = v[3];
    return 1;
}

static void cmd_help() {
    con::putc('\n');
    con::puts("DONOS 0.2 commands\n");
    con::puts("  file : dir ls cat touch cp mv stat hexdump head tail wc del catch\n");
    con::puts("  disk : df mount format install\n");
    con::puts("  exec : start run\n");
    con::puts("  sys  : uname free date uptime pwd whoami history reboot poweroff clear echo help\n");
    con::puts("  boot : loader  (reboot into GUI boot menu)\n");
}

static void cmd_echo(int argc, char **argv) {
    for (int i = 1; i < argc; i++) { con::puts(argv[i]); if (i + 1 < argc) con::putc(' '); }
    con::putc('\n');
}

static void cmd_cat(const char *name) {
    static char buf[8192];
    int n = fs::read(name, buf, sizeof(buf));
    if (n < 0) { con::printf("cat: %s: no such file\n", name); return; }
    con::puts(buf);
    if (n && buf[n - 1] != '\n') con::putc('\n');
}

static void cmd_touch(const char *name) {
    if (fs::size(name) >= 0) return;
    if (fs::write(name, "") == 0) con::printf("touch: created %s\n", name);
    else con::printf("touch: %s failed\n", name);
}

static void cmd_cp(const char *src, const char *dst) {
    static char buf[8192];
    int n = fs::read(src, buf, sizeof(buf));
    if (n < 0) { con::printf("cp: %s: no such file\n", src); return; }
    if (fs::write(dst, buf) == 0) con::printf("cp: %s -> %s (%d bytes)\n", src, dst, n);
    else con::printf("cp: failed\n");
}

static void cmd_mv(const char *src, const char *dst) {
    static char buf[8192];
    int n = fs::read(src, buf, sizeof(buf));
    if (n < 0) { con::printf("mv: %s: no such file\n", src); return; }
    if (fs::write(dst, buf) != 0) { con::printf("mv: write %s failed\n", dst); return; }
    fs::remove(src);
    con::printf("mv: %s -> %s\n", src, dst);
}

static void cmd_df() {
#if defined(__x86_64__)
    const char *drv = ata::driver();
#else
    const char *drv = "none";
#endif
    con::printf("Filesystem  Driver          Size       Free\n");
    con::printf("donfs       %-15s %lu MiB   %lu MiB\n", drv,
                (unsigned long)donfs::total_blocks() * 4 / 1024,
                (unsigned long)donfs::free_blocks() * 4 / 1024);
}

static void cmd_free() {
#if defined(__x86_64__)
    con::puts("              total\n");
    con::puts("Mem:       65536 MiB (mapped 0..64 GiB)\n");
#else
    con::printf("Mem:       %lu MiB\n", (unsigned long)(plat_mem_bytes() / (1024 * 1024)));
#endif
}

static void cmd_uname() {
    con::printf("%s %s  %s  build %s\n", DONOS_NAME, DONOS_VERSION, plat_name(), DONOS_BUILD);
}

static void cmd_stat(const char *name) {
    int n = fs::size(name);
    if (n < 0) { con::printf("stat: %s: no such file\n", name); return; }
    con::printf("  File: %s\n  Size: %d bytes\n", name, n);
}

static void cmd_hexdump(const char *name) {
    static uint8_t buf[4096];
    int n = fs::read(name, (char *)buf, sizeof(buf));
    if (n < 0) { con::printf("hexdump: %s: no such file\n", name); return; }
    for (int i = 0; i < n; i += 16) {
        con::printf("%08x  ", i);
        for (int j = 0; j < 16; j++) {
            if (i + j < n) con::printf("%02x ", buf[i + j]);
            else con::puts("   ");
        }
        con::puts(" |");
        for (int j = 0; j < 16 && i + j < n; j++) {
            char c = (char)buf[i + j];
            con::putc((c >= 32 && c < 127) ? c : '.');
        }
        con::puts("|\n");
    }
}

static void cmd_head(const char *name, int lines) {
    static char buf[8192];
    int n = fs::read(name, buf, sizeof(buf));
    if (n < 0) { con::printf("head: %s: no such file\n", name); return; }
    int cnt = 0;
    for (int i = 0; i < n && cnt < lines; i++) {
        con::putc(buf[i]);
        if (buf[i] == '\n') cnt++;
    }
}

static void cmd_tail(const char *name, int lines) {
    static char buf[8192];
    int n = fs::read(name, buf, sizeof(buf));
    if (n < 0) { con::printf("tail: %s: no such file\n", name); return; }
    int cnt = 0, start = n;
    for (int i = n - 1; i >= 0; i--) {
        if (buf[i] == '\n') { cnt++; if (cnt > lines) { start = i + 1; break; } }
    }
    for (int i = start; i < n; i++) con::putc(buf[i]);
}

static void cmd_wc(const char *name) {
    static char buf[8192];
    int n = fs::read(name, buf, sizeof(buf));
    if (n < 0) { con::printf("wc: %s: no such file\n", name); return; }
    int lines = 0, words = 0, inword = 0;
    for (int i = 0; i < n; i++) {
        if (buf[i] == '\n') lines++;
        if (buf[i] == ' ' || buf[i] == '\t' || buf[i] == '\n') inword = 0;
        else if (!inword) { inword = 1; words++; }
    }
    con::printf("  %d  %d  %d  %s\n", lines, words, n, name);
}

#if defined(__x86_64__)
static uint8_t cmos_read(uint8_t reg) {
    asm volatile("outb %0, %1" ::"a"(reg), "Nd"((uint16_t)0x70));
    uint8_t v;
    asm volatile("inb %1, %0" : "=a"(v) : "Nd"((uint16_t)0x71));
    return v;
}
static uint8_t bcd(uint8_t v) { return (uint8_t)((v >> 4) * 10 + (v & 0x0F)); }
#endif

static void cmd_date() {
#if defined(__x86_64__)
    uint8_t s = bcd(cmos_read(0x00)), mi = bcd(cmos_read(0x02));
    uint8_t h = bcd(cmos_read(0x04)), d = bcd(cmos_read(0x07));
    uint8_t mo = bcd(cmos_read(0x08)), y = bcd(cmos_read(0x09));
    con::printf("20%02d-%02d-%02d %02d:%02d:%02d (RTC)\n", y, mo, d, h, mi, s);
#else
    con::printf("uptime %lu s\n", (unsigned long)(plat_millis() / 1000));
#endif
}

static void cmd_mount() {
#if defined(__x86_64__)
    part::Entry e[32];
    int n = part::scan(e, 32);
    con::printf("device           fs      size        mount\n");
    for (int i = 0; i < n; i++) {
        if (e[i].type != 1 && e[i].type != 2 && e[i].type != 4) continue;  /* 只显示有文件系统的 */
        const char *fsn = (e[i].type == 1) ? "raw" : (e[i].type == 2) ? "donfs" :
                          (e[i].type == 4) ? "exfat" : "?";
        const char *mnt = (e[i].type == 2) ? "/" : (e[i].type == 4) ? "/mnt/data" : "";
        if (e[i].type == 4) {
            if (exfat::mount(e[i].lba, e[i].sectors))
                con::printf("LBA %-10lu   %-6s  %-8lu MiB  %s [%s]\n", (unsigned long)e[i].lba, fsn,
                            (unsigned long)(e[i].sectors / 2048), mnt, exfat::label());
            else
                con::printf("LBA %-10lu   %-6s  %-8lu MiB  %s (mount fail)\n", (unsigned long)e[i].lba, fsn,
                            (unsigned long)(e[i].sectors / 2048), mnt);
            continue;
        }
        con::printf("LBA %-10lu   %-6s  %-8lu MiB  %s\n", (unsigned long)e[i].lba, fsn,
                    (unsigned long)(e[i].sectors / 2048), mnt);
    }
#else
    con::puts("(no block devices)\n");
#endif
}

static void cmd_ls_exfat() {
    if (!exfat::mounted()) { con::puts("exfat: not mounted\n"); return; }
    char names[32][32];
    int n = exfat::list(names, 32);
    if (!n) { con::puts("(empty)\n"); return; }
    for (int i = 0; i < n; i++) con::printf("  %-20s %6d B\n", names[i], exfat::size(names[i]));
    con::printf("%d file(s) in /mnt/data (exfat)\n", n);
}

void run_line(const char *line) {
    char buf[LINE_MAX];
    kstrncpy(buf, line, LINE_MAX - 1);
    buf[LINE_MAX - 1] = 0;

    char *argv[16];
    int argc = split(buf, argv, 16);
    if (argc == 0) return;

    const char *cmd = argv[0];
    if (!kstrcmp(cmd, "help")) cmd_help();
    else if (!kstrcmp(cmd, "dmount")) {
        if (argc < 2) con::puts("usage: dmount <image.dng>\n");
        else if (dmount::open(argv[1])) { con::printf("dmount: %s mounted\n", argv[1]); dmount::info(); }
        else con::puts("dmount: failed (need contiguous file)\n");
    }
    else if (!kstrcmp(cmd, "dumount")) { dmount::close(); con::puts("dumount: ok\n"); }
    else if (!kstrcmp(cmd, "dinfo")) dmount::info();
    else if (!kstrcmp(cmd, "dxe")) { if (argc < 2) con::puts("usage: dxe <p.dxe>\n"); else dxe::run(argv[1]); }
    else if (!kstrcmp(cmd, "dosh")) { if (argc < 2) con::puts("usage: dosh <s.dosh>\n"); else dosh::run(argv[1]); }
    else if (!kstrcmp(cmd, "echo")) cmd_echo(argc, argv);
    else if (!kstrcmp(cmd, "clear") || !kstrcmp(cmd, "cls")) con::clear();
    else if (!kstrcmp(cmd, "cat")) { if (argc < 2) con::puts("usage: cat <file>\n"); else cmd_cat(argv[1]); }
    else if (!kstrcmp(cmd, "touch")) { if (argc < 2) con::puts("usage: touch <file>\n"); else cmd_touch(argv[1]); }
    else if (!kstrcmp(cmd, "cp")) { if (argc < 3) con::puts("usage: cp <src> <dst>\n"); else cmd_cp(argv[1], argv[2]); }
    else if (!kstrcmp(cmd, "mv")) { if (argc < 3) con::puts("usage: mv <src> <dst>\n"); else cmd_mv(argv[1], argv[2]); }
    else if (!kstrcmp(cmd, "df")) cmd_df();
    else if (!kstrcmp(cmd, "free")) cmd_free();
    else if (!kstrcmp(cmd, "uname")) cmd_uname();
    else if (!kstrcmp(cmd, "mount")) cmd_mount();
    else if (!kstrcmp(cmd, "stat")) { if (argc < 2) con::puts("usage: stat <file>\n"); else cmd_stat(argv[1]); }
    else if (!kstrcmp(cmd, "hexdump")) { if (argc < 2) con::puts("usage: hexdump <file>\n"); else cmd_hexdump(argv[1]); }
    else if (!kstrcmp(cmd, "head")) { if (argc < 2) con::puts("usage: head <file> [lines]\n"); else cmd_head(argv[1], argc > 2 ? katoi(argv[2]) : 10); }
    else if (!kstrcmp(cmd, "tail")) { if (argc < 2) con::puts("usage: tail <file> [lines]\n"); else cmd_tail(argv[1], argc > 2 ? katoi(argv[2]) : 10); }
    else if (!kstrcmp(cmd, "wc")) { if (argc < 2) con::puts("usage: wc <file>\n"); else cmd_wc(argv[1]); }
    else if (!kstrcmp(cmd, "date")) cmd_date();
    else if (!kstrcmp(cmd, "uptime")) con::printf("up %lu s\n", (unsigned long)(plat_millis() / 1000));
    else if (!kstrcmp(cmd, "pwd")) con::puts("/\n");
    else if (!kstrcmp(cmd, "whoami")) con::puts("root\n");
    else if (!kstrcmp(cmd, "loader")) {
        fs::write("loader.flag", "1");
        con::puts("loader: rebooting into GUI boot menu...\n");
        plat_sleep_ms(400);
        plat_reboot();
    }
    else if (!kstrcmp(cmd, "reboot")) {
        fs::write("loader.flag", "1");   // 重启后进 GUI 引导菜单
        con::puts("rebooting (GUI boot menu on next start)...\n");
        plat_sleep_ms(200);
        plat_reboot();
    }
    else if (!kstrcmp(cmd, "poweroff") || !kstrcmp(cmd, "halt")) {
        fs::remove("running.flag");      // 正常关机 -> 下次冷启动不弹菜单
        con::puts("power off\n");
        plat_poweroff();
    }
    else if (!kstrcmp(cmd, "reg")) {
        if (argc > 1 && !kstrcmp(argv[1], "set") && argc > 3) {
            registry::set(argv[2], argv[3]);
            con::printf("reg: %s = %s\n", argv[2], argv[3]);
        } else if (argc > 1 && !kstrcmp(argv[1], "get") && argc > 2) {
            char v[128];
            if (registry::get(argv[2], v, sizeof(v)) == 0) con::printf("%s = %s\n", argv[2], v);
            else con::puts("reg: not found\n");
        } else if (argc > 1 && !kstrcmp(argv[1], "del") && argc > 2) {
            con::printf("reg: %s\n", registry::del(argv[2]) == 0 ? "deleted" : "not found");
        } else {
            con::printf("registry: %d key(s)\n", registry::count());
            registry::dump();
        }
    }
    else if (!kstrcmp(cmd, "win10")) {
        con::puts("win10: graphical layer removed to save memory\n");
    }
    else if (!kstrcmp(cmd, "game")) {
        con::puts("game: 3D module not built into this image\n");
    }
    else if (!kstrcmp(cmd, "browser")) {
        if (argc < 2) { con::puts("usage: browser <host> [path]\n"); return; }
        if (!net::ok()) { con::puts("browser: network not up\n"); return; }
        const char *host = argv[1];
        const char *path = argc > 2 ? argv[2] : "/";
        uint32_t ip = 0;
        // 数字 IP 直接跳过 DNS
        int a = 0, b = 0, c = 0, d = 0;
        if (sscanf_ip(host, &a, &b, &c, &d)) {
            ip = (uint32_t)a | ((uint32_t)b << 8) | ((uint32_t)c << 16) | ((uint32_t)d << 24);
            con::printf("browser: using ip %s\n", host);
        } else {
            con::printf("browser: resolving %s ...\n", host);
            ip = net::dns_resolve(host, 3000);
            if (!ip) { con::puts("browser: dns failed\n"); return; }
        }
        con::printf("browser: %s -> %u.%u.%u.%u\n", host,
                    ip & 0xFF, (ip >> 8) & 0xFF, (ip >> 16) & 0xFF, (ip >> 24) & 0xFF);
        if (!net::tcp_connect(ip, 80, 3000)) { con::puts("browser: connect failed\n"); return; }
        char req[256];
        int n = 0;
        const char *p1 = "GET ";
        while (*p1) req[n++] = *p1++;
        for (const char *p = path; *p; p++) req[n++] = *p;
        const char *p2 = " HTTP/1.0\r\nHost: ";
        while (*p2) req[n++] = *p2++;
        for (const char *p = host; *p; p++) req[n++] = *p;
        const char *p3 = "\r\nUser-Agent: DONOS/0.2.3\r\nConnection: close\r\n\r\n";
        while (*p3) req[n++] = *p3++;
        net::tcp_send_data(ip, 80, req, n);
        con::puts("browser: --- response ---\n");
        static char buf[512];
        int total = 0;
        for (int i = 0; i < 40; i++) {
            int r = net::tcp_recv_data(buf, sizeof(buf) - 1, 500);
            if (r <= 0) break;
            buf[r] = 0;
            con::puts(buf);
            total += r;
            if (total > 3000) break;
        }
        con::printf("\nbrowser: %d bytes\n", total);
    }
    else if (!kstrcmp(cmd, "start") || !kstrcmp(cmd, "run")) {
        if (argc < 2) { con::puts("usage: start <file.exe>\n"); return; }
        static char out[128];
        int r = pe::run(argv[1], out, sizeof(out));
        if (r == 0) con::printf("start: %s ok - %s\n", argv[1], out);
        else con::printf("start: %s failed (%d)\n", argv[1], r);
    }
    else if (!kstrcmp(cmd, "dir")) {
        if (argc > 1 && !kstrcmp(argv[1], "exfat")) cmd_ls_exfat();
        else cmd_dir();
    }
    else if (!kstrcmp(cmd, "del")) cmd_del(argc, argv);
    else if (!kstrcmp(cmd, "catch")) cmd_catch(argc, argv);
    else if (!kstrcmp(cmd, "install")) {
        con::puts("installer: starting...\n");
        installer::run();
    }
    else if (!kstrcmp(cmd, "format")) {
        const char *t = argc > 1 ? argv[1] : "donfs";
        uint64_t lba = donfs::part_lba(), secs = donfs::part_sectors();
        if (!lba) { con::puts("format: no donfs partition\n"); return; }
        con::printf("format: %s on LBA %lu (%lu sectors)\n", t, (unsigned long)lba, (unsigned long)secs);
        int ok = 0;
        if (!kstrcmp(t, "ext2"))      ok = ext2::format(lba, secs, "DONOS-EXT2", 0) ? 1 : 0;
        else if (!kstrcmp(t, "ext4")) ok = ext2::format(lba, secs, "DONOS-EXT4", 1) ? 1 : 0;
        else                          ok = donfs::format(lba, secs, "DONOS") ? 1 : 0;
        fs::init();
        con::printf("format: %s %s\n", t, ok ? "done" : "failed");
    }
    else con::printf("%s: unknown command (supported: dir, del, catch)\n", cmd);
}

// ------------------------------------------------------------------ 输入
void prompt() {
    con::set_attr(ATTR_DEFAULT);
    g_prompt_row = con::cursor_y();
    g_prompt_col = con::cursor_x();
    con::puts(PROMPT);
    con::place_cursor(g_prompt_col + 7, g_prompt_row);
    g_len = 0; g_cur = 0; g_hist_pos = 0; g_line[0] = 0;
    g_ready = 1;
}

void feed(int key) {
    if (!g_ready) return;

    if (key == '\n' || key == '\r') {
        con::putc('\n');
        g_line[g_len] = 0;
        hist_add(g_line);
        g_ready = 0;
        run_line(g_line);
        prompt();
        return;
    }
    if (key == '\b' || key == 127) { delete_back(); return; }
    if (key == 9) { tab_complete(); return; }   // TAB 补全
    if (key == KEY_DEL) { delete_forward(); return; }
    if (key == KEY_LEFT)  { if (g_cur > 0)     { g_cur--; con::place_cursor(g_prompt_col + g_cur, g_prompt_row); } return; }
    if (key == KEY_RIGHT) { if (g_cur < g_len) { g_cur++; con::place_cursor(g_prompt_col + g_cur, g_prompt_row); } return; }
    if (key == KEY_HOME)  { g_cur = 0;     con::place_cursor(g_prompt_col, g_prompt_row); return; }
    if (key == KEY_END)   { g_cur = g_len; con::place_cursor(g_prompt_col + g_cur, g_prompt_row); return; }
    if (key == KEY_UP)   { if (g_hist_pos < g_hist_count && g_hist_pos < HIST_MAX) { g_hist_pos++; load_hist(g_hist_pos); } return; }
    if (key == KEY_DOWN) {
        if (g_hist_pos > 1) { g_hist_pos--; load_hist(g_hist_pos); }
        else if (g_hist_pos == 1) { g_hist_pos = 0; g_len = 0; g_cur = 0; g_line[0] = 0; redraw_line(); }
        return;
    }
    if (key < 0) return;
    if (key >= 32 && key < 127) insert_char((char)key);
}

void init() {
    g_len = g_cur = g_hist_count = g_hist_pos = 0;
    g_line[0] = 0;
    fs::init();
}

} // namespace shell
