# DONOS

一个用 **freestanding C++17 + 汇编** 从零写的 x86_64 操作系统。
纯黑屏、闪烁光标、命令行，全部自研：引导器、文件系统、驱动、PE 加载器、网络栈。

```
DONOS 0.7.0  x86_64
boot: all-stage v2.0 (128 sectors / 64 KiB window, load @ 0x20000, semi-mount)
partition: MBR, 24 entry
shell: ready
```

## 特性

**引导（all-stage v2.0）**
- 446 字节 MBR 引导器：PC speaker 开机音、引导路径标记、读盘进度点、阶段字母 `M/P/R/S/J/X`
- UEFI 路径：`BOOTX64.EFI`（PE32+）内嵌内核，导出 GOP 帧缓冲，内核直接画字到显卡
- 半挂载：引导时只登记分区，挂载延迟到首次访问
- GPT / MBR 双分区表解析

**文件系统**
- DONFS（自研）：4 KiB 块、32 位块号、单分区上限 1 TiB
- ext2/ext4 兼容、exFAT 只读
- 24 分区布局：system / donfs / all-stage / 12 个系统分区 / exFAT 交换区…

**存储**
- ATA(IDE) PIO、AHCI(SATA/M.2)、NVMe

**执行**
- PE32/PE32+ 加载器（导入表 IAT 绑定）
- Win32 子集：窗口/GDI/注册表/COM 桩/TLS/SEH/文件 API
- **DXE** 程序格式（`DXE1` 魔数 + 64 位机器码）
- **DOSH** 脚本格式（逐行解释）

**网络**
- e1000、ARP / IPv4 / UDP / DHCP / DNS / TCP
- SHA-256 / HMAC-SHA256 / HKDF

**命令**
```
file : dir ls cat touch cp mv stat hexdump head tail wc del catch
disk : df mount format install dmount dumount dinfo
exec : start run dxe dosh
sys  : uname free date uptime pwd whoami history reboot poweroff clear echo help
boot : loader
```

## 构建

需要 `x86_64-linux-gnu-*` 工具链、`xorriso`、`mtools`、`python3`、`mkfs.vfat`。

```bash
make x86                      # 编译内核
make out/donos.dng            # 软盘镜像
make out/donos-24.dng         # 24 分区镜像（88 MiB）
make out/donos.iso            # 双引导 ISO
```

运行：

```bash
# Legacy
qemu-system-x86_64 -drive format=raw,if=ide,file=out/donos-24.dng -m 256

# UEFI
qemu-system-x86_64 -bios /usr/share/qemu/OVMF.fd -M q35 -m 1024 \
    -drive format=raw,if=ide,file=out/donos-24.dng
```

## 目录

```
arch/x86_64/   32/64 位入口、链接脚本、平台层（VGA / GOP 控制台）
boot/          MBR 引导器、all-stage、UEFI 应用、跳转 trampoline
kernel/        内核主体（文件系统、驱动、网络、兼容层、shell）
include/       donos.h（全局声明）、font8x16.h
tools/         镜像生成器（mkdng / mkdnfs / mkuefi / mkexe …）
run/           QEMU 自动化测试脚本
```

## 关键约束

- **内核必须 ≤ 64 KiB**：MBR 引导器一次读 128 扇区（64 KiB）到 `0x20000`。当前 65462 字节，只剩 74 字节。
- **MBR 必须 ≤ 446 字节**：当前 417 字节。
- 内核是位置相关代码，链接地址固定 `0x20000`。

## 许可

除特别注明外，本项目以 **GPL-2.0** 发布。

`include/font8x16.h` 的 8×16 字模取自 Linux 内核 `lib/fonts/font_8x16.c`（GPL-2.0）。
