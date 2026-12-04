# DONOS —— 纯黑命令行内核 (x86_64)
# make all / make x86 / make arm / make clean

X86_CXX  ?= x86_64-linux-gnu-g++
X86_LD   ?= x86_64-linux-gnu-ld
X86_OC   ?= x86_64-linux-gnu-objcopy

INCLUDES := -Iinclude

CXXFLAGS_COMMON := -std=c++17 -Os -Wall -Wextra \
                   -ffreestanding -fno-exceptions -fno-rtti \
                   -fno-stack-protector -fno-pic -fno-pie \
                   -fno-asynchronous-unwind-tables -nostdlib $(INCLUDES)

X86FLAGS := $(CXXFLAGS_COMMON) -m64 -mno-red-zone -mcmodel=kernel -mno-sse -mno-mmx

KERNEL_HDR := include/donos.h include/font8x16.h
KPARTS := main console shell fs log string ata donfs ext2 part installer pe win32 guiloader e1000 net crypto vga13 usb xhci registry com winapi_ext linux_compat boot_mech boot_mech2 dmount pci ahci nvme blk cpu exfat

OUT := out

X86_KOBJS := $(addprefix $(OUT)/x86_64_,$(addsuffix .o,$(KPARTS))) $(OUT)/x86_64_arch.o \
             $(OUT)/x86_64_boot32.o $(OUT)/x86_64_entry64.o $(OUT)/x86_64_svga.o $(OUT)/bootloader_blob.o $(OUT)/hello_exe_blob.o $(OUT)/gui_exe_blob.o

all: x86 arm iso gz dng

x86: $(OUT)/donos-x86.img

$(OUT):
	@mkdir -p $(OUT)

# ================= x86_64: 引导扇区 + 32 位 stage2 + 64 位内核 (单文件镜像) =================
$(OUT)/x86_64_%.o: kernel/%.cpp $(KERNEL_HDR) | $(OUT)
	$(X86_CXX) $(X86FLAGS) -c $< -o $@

$(OUT)/x86_64_svga.o: arch/x86_64/svga.cpp
	$(X86_CXX) $(X86FLAGS) -c $< -o $@

$(OUT)/x86_64_arch.o: arch/x86_64/arch.cpp $(KERNEL_HDR) | $(OUT)
	$(X86_CXX) $(X86FLAGS) -c $< -o $@

$(OUT)/x86_64_boot32.o: arch/x86_64/boot32.S | $(OUT)
	$(X86_CXX) -c $< -o $@

$(OUT)/x86_64_entry64.o: arch/x86_64/entry64.S | $(OUT)
	$(X86_CXX) -c $< -o $@

$(OUT)/kernel-x86.elf: $(X86_KOBJS) arch/x86_64/linker.ld
	$(X86_LD) -T arch/x86_64/linker.ld -nostdlib -z max-page-size=0x1000 -o $@ $(X86_KOBJS)

$(OUT)/kernel-x86.flat: $(OUT)/kernel-x86.elf
	$(X86_OC) -O binary $< $@
	@echo "  stage2 = $$(stat -c %s $@) bytes"

$(OUT)/x86_64_mbr.o: arch/x86_64/mbr.S $(OUT)/kernel-x86.flat | $(OUT)
	@n=$$(( ($$(stat -c %s $(OUT)/kernel-x86.flat) + 9215) / 9216 )); \
	  test $$n -le 79 || { echo "stage2 too large"; exit 1; }; \
	  echo "  bootloader loads $$n track(s)"; \
	  $(X86_CXX) -m32 -DTRACKS=$$n -c $< -o $@

$(OUT)/mbr.bin: $(OUT)/x86_64_mbr.o
	$(X86_LD) -m elf_i386 -Ttext 0x7c00 --oformat binary -o $@ $<
	@test $$(stat -c %s $@) -eq 512 || { echo "\nMBR size $$(stat -c %s $@) != 512"; exit 1; }

$(OUT)/donos-x86.img: $(OUT)/mbr.bin $(OUT)/kernel-x86.flat
	@rm -f $@ && truncate -s 1474560 $@
	@dd if=$(OUT)/mbr.bin of=$@ bs=512 seek=0 conv=notrunc status=none
	@dd if=$(OUT)/kernel-x86.flat of=$@ bs=512 seek=18 conv=notrunc status=none
	@echo "  ==> $@ (bootable floppy image, stage2 at LBA 18)"

# ---------------- x86_64 可引导 CD (El Torito no-emulation) ----------------
# CD 版 stage2 直接链接到 0x7E00 (紧接 512 字节引导头), 无需任何搬运
$(OUT)/kernel-x86-cd.elf: $(X86_KOBJS) arch/x86_64/linker-cd.ld
	$(X86_LD) -T arch/x86_64/linker-cd.ld -nostdlib -z max-page-size=0x1000 -o $@ $(X86_KOBJS)

$(OUT)/kernel-x86-cd.flat: $(OUT)/kernel-x86-cd.elf
	$(X86_OC) -O binary $< $@
	@echo "  cdrom stage2 = $$(stat -c %s $@) bytes (linked at 0x7E00)"

$(OUT)/cdrom-loader.o: arch/x86_64/cdrom.S $(OUT)/kernel-x86-cd.flat | $(OUT)
	@n=$$(stat -c %s $(OUT)/kernel-x86-cd.flat); \
	  sec=$$(( (n + 2047) / 2048 )); \
	  echo "  cdrom stage2 = $$n bytes, $$sec sectors"; \
	  $(X86_CXX) -m32 -DSTAGE2_SECTORS=$$sec -DLBA_BIAS=19 -c $< -o $@

$(OUT)/cdrom-loader.bin: $(OUT)/cdrom-loader.o
	$(X86_LD) -m elf_i386 -Ttext 0x7c00 --oformat binary -o $@ $<
	@test $$(stat -c %s $@) -eq 2048 || { echo "cdrom loader size $$(stat -c %s $@) != 2048"; exit 1; }

$(OUT)/donos-x86.iso: $(OUT)/cdrom-loader.bin $(OUT)/kernel-x86-cd.flat
	@rm -rf $(OUT)/isodir && mkdir -p $(OUT)/isodir/boot
	@cat $(OUT)/cdrom-loader.bin $(OUT)/kernel-x86-cd.flat > $(OUT)/isodir/boot/boot.img
	@sz=$$(stat -c %s $(OUT)/isodir/boot/boot.img); \
	  blocks=$$(( (sz + 2047) / 2048 )); \
	  truncate -s $$(( blocks * 2048 )) $(OUT)/isodir/boot/boot.img; \
	  echo "  cdrom boot image: $$blocks blocks (2048 B each)"; \
	  xorriso -as mkisofs -quiet -o $@ \
	      -b boot/boot.img -no-emul-boot -boot-load-size 4 -boot-info-table \
	      -V DONOS $(OUT)/isodir
	@echo "  ==> $@ ($(shell stat -c %s $@) bytes, bootable CD image)"

# ---------------- donbootloader + dng 镜像 ----------------
DNGTOOL := python3 tools/dngtool.py

$(OUT)/donbootloader.o: boot/allstage/mbr.S | $(OUT)
	$(X86_CXX) -m32 -c $< -o $@

$(OUT)/stage2.o: boot/stage2.S | $(OUT)
	$(X86_CC) -m16 -ffreestanding -fno-pic -c $< -o $@

$(OUT)/stage2.bin: $(OUT)/stage2.o
	$(X86_LD) -m elf_i386 -Ttext 0x8000 --oformat binary -o $@ $< 2>/dev/null || true
	@echo "  ==> $@ (stage2, $(shell wc -c < $@) bytes)"

$(OUT)/donbootloader.bin: $(OUT)/donbootloader.o
	$(X86_LD) -m elf_i386 -Ttext 0x7c00 --oformat binary -o $@ $<
	@test $$(stat -c %s $@) -eq 446 || { echo "donbootloader size $$(stat -c %s $@) != 446"; exit 1; }

$(OUT)/bootloader_blob.o: $(OUT)/donbootloader.bin
	$(X86_LD) -r -b binary -o $@ $<

$(OUT)/hello.exe: tools/mkexe.py | $(OUT)
	python3 tools/mkexe.py $@

$(OUT)/hello_exe_blob.o: $(OUT)/hello.exe
	$(X86_LD) -r -b binary -o $@ $<

$(OUT)/gui.exe: tools/mkgui.py
	python3 tools/mkgui.py $@

$(OUT)/gui_exe_blob.o: $(OUT)/gui.exe
	$(X86_LD) -r -b binary -o $@ $<

$(OUT)/donos.dng: $(OUT)/donbootloader.bin $(OUT)/kernel-x86-cd.flat
	python3 tools/mkdng.py --bootloader $(OUT)/donbootloader.bin \
	    --kernel $(OUT)/kernel-x86-cd.flat --out $@
	@echo "  ==> $@ (MBR: system 0xDA + donfs 0xDB)"

$(OUT)/donos-install.dng: $(OUT)/donbootloader.bin $(OUT)/kernel-x86-cd.flat
	python3 tools/mkdng.py --bootloader $(OUT)/donbootloader.bin \
	    --kernel $(OUT)/kernel-x86-cd.flat --install --out $@
	@echo "  ==> $@ (安装介质: 只有 system 分区)"

# 28 MiB: 4 主分区 + 扩展分区(donosservice/ssd/ddr)
$(OUT)/donos-full.dng: $(OUT)/donbootloader.bin $(OUT)/kernel-x86-cd.flat
	python3 tools/mkdng.py --bootloader $(OUT)/donbootloader.bin \
	    --kernel $(OUT)/kernel-x86-cd.flat --full --out $@
	@echo "  ==> $@ (system/donfs/guiloader + donosservice/ssd/ddr)"

# 24 MiB 四分主区镜像: system + donfs + guiloader + boot
$(OUT)/donos-five.dng: $(OUT)/donbootloader.bin $(OUT)/kernel-x86-cd.flat $(OUT)/gui.exe
	python3 tools/mkdng.py --bootloader $(OUT)/donbootloader.bin \
	    --kernel $(OUT)/kernel-x86-cd.flat --five --out $@
	@dd if=$(OUT)/gui.exe of=$@ bs=512 seek=8192 conv=notrunc status=none
	@echo "  ==> $@ (system/donfs/guiloader/boot)"

# 16 MiB 三分区镜像: system + DONFS + exFAT 数据分区
$(OUT)/donos-hd.dng: $(OUT)/donbootloader.bin $(OUT)/kernel-x86-cd.flat
	python3 tools/mkdng.py --bootloader $(OUT)/donbootloader.bin \
	    --kernel $(OUT)/kernel-x86-cd.flat --hd --out $@
	@truncate -s 12M $(OUT)/exfat-part.img
	@mkfs.exfat -L DONOS-DATA $(OUT)/exfat-part.img >/dev/null 2>&1
	@dd if=$(OUT)/exfat-part.img of=$@ bs=512 seek=8192 conv=notrunc status=none
	@rm -f $(OUT)/exfat-part.img
	@echo "  ==> $@ (system + donfs + exfat, 16 MiB)"

# 可引导 dng 磁盘镜像: [512B donbootloader][17 扇区保留][dng 从 LBA 18]
$(OUT)/donos.dng.img: $(OUT)/donbootloader.bin $(OUT)/donos.dng
	@rm -f $@ && truncate -s 1474560 $@
	@dd if=$(OUT)/donbootloader.bin of=$@ bs=512 seek=0 conv=notrunc status=none
	@dd if=$(OUT)/donos.dng of=$@ bs=512 seek=18 conv=notrunc status=none
	@echo "  ==> $@ (donbootloader + dng, $(shell stat -c %s $@) bytes)"

# ---------------- 含 donbootloader 的可引导 ISO (donbootloader-cd + dng) ----------------
$(OUT)/kernel-x86-cd2.elf: $(X86_KOBJS) arch/x86_64/linker-cd2.ld
	$(X86_LD) -T arch/x86_64/linker-cd2.ld -nostdlib -z max-page-size=0x1000 -o $@ $(X86_KOBJS)

$(OUT)/kernel-x86-cd2.flat: $(OUT)/kernel-x86-cd2.elf
	$(X86_OC) -O binary $< $@
	@echo "  iso kernel = $$(stat -c %s $@) bytes (linked at 0x10000)"

$(OUT)/kernel-x86-cd3.elf: $(X86_KOBJS) arch/x86_64/linker-cd3.ld
	$(X86_LD) -T arch/x86_64/linker-cd3.ld -nostdlib -z max-page-size=0x1000 -o $@ $(X86_KOBJS)

$(OUT)/kernel-x86-cd3.flat: $(OUT)/kernel-x86-cd3.elf
	$(X86_OC) -O binary $< $@

$(OUT)/donos-cd.dng: $(OUT)/kernel-x86-cd3.flat
	$(DNGTOOL) build --arch x86_64 --kernel $< --load 0x8C00 --entry 0x8C00 \
	    --kernel-align 2048 --bootable --out $@

$(OUT)/donbootloader-cd.o: boot/donbootloader-cd.S | $(OUT)
	$(X86_CXX) -m32 -c $< -o $@

$(OUT)/donbootloader-cd.bin: $(OUT)/donbootloader-cd.o
	$(X86_LD) -m elf_i386 -Ttext 0x7c00 --oformat binary -o $@ $<
	@test $$(stat -c %s $@) -eq 2048 || { echo "donbootloader-cd size $$(stat -c %s $@) != 2048"; exit 1; }

$(OUT)/donos-install.iso: $(OUT)/donos-install.dng
	@rm -rf $(OUT)/isodir-inst && mkdir -p $(OUT)/isodir-inst/boot
	@cp $(OUT)/donos-install.dng $(OUT)/isodir-inst/boot/donos-install.dng
	@echo "  iso: El Torito 软盘仿真 (安装介质)"
	@xorriso -as mkisofs -quiet -o $@ -b boot/donos-install.dng -V DONOS-INSTALL $(OUT)/isodir-inst
	@echo "  ==> $@"

$(OUT)/donos-dng.iso: $(OUT)/donos.dng
	@rm -rf $(OUT)/isodir-dng && mkdir -p $(OUT)/isodir-dng/boot
	@cp $(OUT)/donos.dng $(OUT)/isodir-dng/boot/donos.dng
	@echo "  iso: El Torito 软盘仿真, 启动盘就是 donos.dng"
	@xorriso -as mkisofs -quiet -o $@ \
	    -b boot/donos.dng -V DONOS-DNG $(OUT)/isodir-dng
	@echo "  ==> $@"

dng: $(OUT)/donos.dng $(OUT)/donos-hd.dng $(OUT)/donos-five.dng $(OUT)/donos-full.dng $(OUT)/donos-all.iso $(OUT)/donos-install.dng $(OUT)/donos-install.iso $(OUT)/donos-dng.iso

# 合并镜像: 安装器 (El Torito 软盘仿真) + 16 MiB 三分区 dng 一起放进 ISO
$(OUT)/donos-all.iso: $(OUT)/donos-install.dng $(OUT)/donos-hd.dng
	@rm -rf $(OUT)/isodir-all && mkdir -p $(OUT)/isodir-all/boot
	@cp $(OUT)/donos-install.dng $(OUT)/isodir-all/boot/install.img
	@cp $(OUT)/donos-hd.dng $(OUT)/isodir-all/donos-hd.dng
	@printf 'DONOS 0.2 all-in-one\r\n\r\nCD boot : installer (installs MBR + system + DONFS to the first disk)\r\nFile    : /donos-hd.dng - 16 MiB 3-partition image (system + donfs + exfat)\r\n          dd it to a disk or run: qemu-system-x86_64 -drive if=ide,format=raw,file=donos-hd.dng\r\n' > $(OUT)/isodir-all/README.TXT
	@xorriso -as mkisofs -quiet -o $@ -b boot/install.img -V DONOS-ALL $(OUT)/isodir-all
	@echo "  ==> $@ (installer + 16 MiB dng)"

all-iso: $(OUT)/donos-all.iso

# 压缩内核 (分发用)
$(OUT)/donos-x86_64-kernel.gz: $(OUT)/kernel-x86.elf
	gzip -9 -c $< > $@
	@echo "  ==> $@ ($(shell stat -c %s $@) bytes)"

iso: $(OUT)/donos-x86.iso
gz: $(OUT)/donos-x86_64-kernel.gz 
