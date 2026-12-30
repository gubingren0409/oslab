.DEFAULT_GOAL := build
PLATFORM ?= qemu
ifneq ($(PLATFORM),qemu)
ifneq ($(PLATFORM),vf2)
$(error unsupported PLATFORM: $(PLATFORM))
endif
endif

# 引入通用配置文件
include common.mk

# 沿用助教规定的 riscv64-linux-gnu 工具链。
CPUNUM ?= 2
ifneq ($(filter present showcase,$(MAKECMDGOALS)),)
PLUS ?= 1
endif
PLUS ?= 0
SUPPORTED_HARTS = 1 2
ifeq ($(PLATFORM)-$(PLUS),qemu-1)
SUPPORTED_HARTS += 4
endif
ifneq ($(words $(CPUNUM)),1)
$(error select one CPUNUM)
endif
ifeq ($(filter $(SUPPORTED_HARTS),$(CPUNUM)),)
$(error Lab9 supports CPUNUM=$(SUPPORTED_HARTS))
endif
# 两个平台的生成文件完全隔离。
TARGET = target/$(PLATFORM)/lab9
# Optional Lab9 extensions use their own objects and filesystem.
ifeq ($(PLUS),1)
TARGET := $(TARGET)/plus
CFLAGS += -DOSLAB_PLUS
COW ?= 1
ifeq ($(COW),1)
CFLAGS += -DOSLAB_COW
else ifeq ($(COW),0)
TARGET := $(TARGET)/eager
else
$(error COW must be 0 or 1)
endif
MLFQ ?= 1
ifeq ($(MLFQ),1)
CFLAGS += -DOSLAB_MLFQ
else ifeq ($(MLFQ),0)
TARGET := $(TARGET)/rr
else
$(error MLFQ must be 0 or 1)
endif
else ifneq ($(PLUS),0)
$(error PLUS must be 0 or 1)
endif
LEGACY_TEST ?= $(if $(filter lab6 lab6_% lab8,$(TEST)),1,0)
ifeq ($(LEGACY_TEST),1)
TARGET := $(TARGET)/legacy
CFLAGS += -DOSLAB_LEGACY_TEST
endif
FS_TEST ?= 0
CFLAGS += -DFS_TEST=$(FS_TEST)
ifneq ($(FS_TEST),0)
TARGET := $(TARGET)/fstest$(FS_TEST)
endif
FS_ENABLED ?= 1
# Optional volatile demo disk. No SDIO/VirtIO driver or external disk is needed.
RAMDISK ?= 0
ifeq ($(RAMDISK),1)
ifneq ($(FS_ENABLED),1)
$(error RAMDISK requires FS_ENABLED=1)
endif
TARGET := $(TARGET)/ramdisk
CFLAGS += -DOSLAB_RAMDISK
else ifneq ($(RAMDISK),0)
$(error RAMDISK must be 0 or 1)
endif
NBUFFER ?= 16384
SDIO_FS_FIRST_SECTOR ?= 0
SDIO_FS_SECTORS ?= 0
ifeq ($(PLATFORM),vf2)
TARGET := $(TARGET)/sd$(SDIO_FS_FIRST_SECTOR)-$(SDIO_FS_SECTORS)
endif
CFLAGS += -DFS_ENABLED=$(FS_ENABLED) -DN_BUFFER=$(NBUFFER)
CFLAGS += -DSDIO_FS_FIRST_SECTOR=$(SDIO_FS_FIRST_SECTOR)UL -DSDIO_FS_SECTORS=$(SDIO_FS_SECTORS)UL
ifeq ($(FS_ENABLED),0)
TARGET := $(TARGET)/nofs
endif
TARGET := $(TARGET)/buffers$(NBUFFER)
ifeq ($(PLATFORM),qemu)
ifneq ($(CPUNUM),2)
TARGET := $(TARGET)/hart$(CPUNUM)
endif
endif
TEST ?=
ifneq ($(TEST),)
TARGET := $(TARGET)/$(TEST)
endif
ifeq ($(SELFTEST),1)
TARGET := $(TARGET)/selftest
CFLAGS += -DOSLAB_SELFTEST
endif
CFLAGS += -I$(TARGET)/user -Isrc/user -DQEMU_HARTS=$(CPUNUM)
# mkfs packs complete ELF files. Keep debug paths independent of the checkout.
USER_CFLAGS = $(CFLAGS) -msmall-data-limit=0 -ffunction-sections -ffile-prefix-map=$(CURDIR)=.
ifeq ($(PLATFORM),vf2)
CFLAGS += -DVISIONFIVE2
endif
# 定义各模块路径
KernelPath = src/kernel
UserPath = src/user
# 内核链接脚本
KERNEL_LD  = $(TARGET)/kernel/kernel.ld
# 用户程序链接脚本 (用户程序从USER_BASE = 0x1000开始执行)
USER_LD    = user.ld
# 定义内核目标文件路径
ELFKernel = $(TARGET)/kernel/kernel-$(PLATFORM).elf
NakedKernel = $(TARGET)/kernel/kernel-$(PLATFORM).bin
# 定义用户程序的目标文件路径
ELFUser = $(TARGET)/user/initcode.elf
NakedUser = $(TARGET)/user/initcode.bin
# initcode数组的头文件 (由proc.c直接#include)
InitcodeHeader = $(TARGET)/user/initcode.h
USER_PROGRAMS = test_1 test_2 test_3 test_4 edge elfprobe fsprobe persistprobe
ifeq ($(TEST),shell)
USER_PROGRAMS += sh
ifeq ($(PLUS),1)
USER_PROGRAMS += cowtest ps schedtest pipetest wc grep maptest iotest demo ktest crc32 fattest
CFLAGS += -DOSLAB_FAT
MKFS_FLAGS = -DOSLAB_FAT
$(TARGET)/fat.img: tools/mkfat12.py $(TARGET)/packed/ps.elf
	python3 -B $< $(TARGET)/packed/ps.elf $@
$(TARGET)/kernel/fs/fatblob.o: src/kernel/fs/fatblob.S $(TARGET)/fat.img | $(TARGET)
	$(CC) $(CFLAGS) -DFAT_IMAGE=\"$(TARGET)/fat.img\" -c -o $@ $<
endif
endif
USER_PROGRAM_ELFS = $(addprefix $(TARGET)/user/,$(addsuffix .elf,$(USER_PROGRAMS)))
USER_PROGRAM_OBJS = $(addprefix $(TARGET)/user/,$(addsuffix .o,$(USER_PROGRAMS)))
USER_LIBRARY = $(TARGET)/user/help.o $(TARGET)/user/syscall.o
ifeq ($(PLUS),1)
USER_PROGRAM_OBJS += $(TARGET)/user/pipeline.o
$(TARGET)/user/sh.elf: $(TARGET)/user/pipeline.o
endif
DISK_PROGRAMS = $(USER_PROGRAM_ELFS)
ifeq ($(PLUS),1)
# Keep the unmodified ELF with DWARF for GDB. Only strip the filesystem copy.
DISK_PROGRAMS = $(patsubst $(TARGET)/user/%,$(TARGET)/packed/%,$(USER_PROGRAM_ELFS))
$(TARGET)/packed/%.elf: $(TARGET)/user/%.elf
	@mkdir -p $(@D)
	$(OBJCOPY) --strip-debug $< $@
endif

# 收集内核源代码文件（.c和.S汇编文件）
KernelSourceFile = $(wildcard $(KernelPath)/*.c) $(wildcard $(KernelPath)/*.S)
KernelSourceFile += $(wildcard $(KernelPath)/*/*.c) $(wildcard $(KernelPath)/*/*.S)
ifeq ($(RAMDISK),1)
KernelSourceFile := $(filter-out $(KernelPath)/fs/virtio.c $(KernelPath)/fs/sdio.c,$(KernelSourceFile))
else ifeq ($(PLATFORM),qemu)
KernelSourceFile := $(filter-out $(KernelPath)/fs/sdio.c $(KernelPath)/fs/ramdisk.S,$(KernelSourceFile))
else
KernelSourceFile := $(filter-out $(KernelPath)/fs/virtio.c $(KernelPath)/fs/ramdisk.S,$(KernelSourceFile))
endif
# 收集用户态源代码文件
UserSourceFile = $(if $(TEST),tests/user/$(TEST).c,$(UserPath)/initcode.c)

# 生成目标文件（.o）路径列表
KernelOBJ = $(patsubst $(KernelPath)/%.S, $(TARGET)/kernel/%.o, $(filter %.S, $(KernelSourceFile)))
KernelOBJ += $(patsubst $(KernelPath)/%.c, $(TARGET)/kernel/%.o, $(filter %.c, $(KernelSourceFile)))
UserOBJ = $(TARGET)/user/initcode.o
ifeq ($(SELFTEST),1)
KernelOBJ += $(TARGET)/kernel/selftest.o
endif

ifeq ($(RAMDISK),1)
# Only this generated template is replaced on rebuild. disk.img is never opened.
$(TARGET)/kernel/fs/ramdisk.o: src/kernel/fs/ramdisk.S $(TARGET)/mkfs $(DISK_PROGRAMS) | $(TARGET)
	$(TARGET)/mkfs $(TARGET)/template-$$$$.img 256 256 $(DISK_PROGRAMS) && mv $(TARGET)/template-$$$$.img $(TARGET)/template.img
	$(CC) $(CFLAGS) -DRAM_IMAGE=\"$(TARGET)/template.img\" -c -o $@ $<
endif

# QEMU模拟器配置
QEMU     = qemu-system-riscv64  # 指定QEMU程序
QEMUOPTS = -machine virt -bios default -kernel $(ELFKernel)  # 使用OpenSBI启动S-mode内核
QEMUOPTS += -m 130M -smp $(CPUNUM) -nographic  # 物理内存从0x80000000到0x88200000
DISKIMG ?= $(TARGET)/disk.img
ifeq ($(PLATFORM)-$(FS_ENABLED)-$(RAMDISK),qemu-1-0)
QEMUOPTS += -drive file=$(DISKIMG),if=none,format=raw,id=fs0 -device virtio-blk-device,drive=fs0,bus=virtio-mmio-bus.0
run debug: disk
endif

.PHONY: disk print-target
print-target:
	@echo $(TARGET)
ifeq ($(RAMDISK),1)
disk: $(TARGET)/kernel/fs/ramdisk.o
else
disk: $(TARGET)/mkfs $(DISK_PROGRAMS) | $(TARGET)
	@test -e "$(DISKIMG)" || $(TARGET)/mkfs "$(DISKIMG)" 1310720 65536 $(DISK_PROGRAMS)
endif
$(TARGET)/mkfs: src/mkfs/mkfs.c src/mkfs/mkfs.h | $(TARGET)
	gcc $(MKFS_FLAGS) -std=gnu17 -Wall -Wextra -Werror -O2 -D_FILE_OFFSET_BITS=64 $< -o $@

# 调试相关配置
GDBPORT = $(shell expr `id -u` % 5000 + 25000)  # 动态计算GDB端口号
# 根据QEMU版本选择合适的GDB调试参数
QEMUGDB = $(shell if $(QEMU) -help | grep -q '^-gdb'; \
	then echo "-gdb tcp::$(GDBPORT)"; \
	else echo "-s -p $(GDBPORT)"; fi)

# 引入编译器生成的依赖文件(.d)
# CFLAGS中的-MD会为每个.o生成同名的.d文件, 里面记录了该目标文件依赖的所有头文件
# 不引入它们的话, 修改头文件(例如timer/type.h中的INTERVAL)不会触发重新编译
-include $(KernelOBJ:.o=.d) $(UserOBJ:.o=.d)
-include $(USER_PROGRAM_OBJS:.o=.d) $(USER_LIBRARY:.o=.d)

# 生成GDB初始化文件
.PHONY: FORCE
FORCE:
.gdbinit: .gdbinit.tmpl-riscv FORCE
	sed -e "s/:1234/:$(GDBPORT)/" -e "s|@KERNEL@|$(ELFKernel)|" < $< > $@

# 运行目标：先构建再启动QEMU
.PHONY: build run debug clean
ifeq ($(PLATFORM),qemu)
run: build
	$(QEMU) $(QEMUOPTS)

# 交互入口单独使用 shell/ 子目录及磁盘，默认 run 仍执行原测试。
.PHONY: shell showcase present
present:
	python3 -B -u tools/test-shell.py --present $(CPUNUM)
showcase:
	$(MAKE) run TEST=shell PLUS=1 RAMDISK=1
shell:
	$(MAKE) run TEST=shell

# 调试目标：启动带GDB调试的QEMU
debug: $(ELFKernel) .gdbinit
	$(QEMU) $(QEMUOPTS) -S $(QEMUGDB)
else
run debug:
	@echo "PLATFORM=vf2: use U-Boot booti"
	@exit 1
endif

# 构建目标：创建输出目录并编译内核
build: $(TARGET) $(ELFKernel)
ifeq ($(PLATFORM),vf2)
build: $(NakedKernel)
endif

# 创建输出目录结构（如果不存在）
.PHONY: $(TARGET)
$(TARGET):
	@mkdir -p $(TARGET)/kernel
	@mkdir -p $(TARGET)/kernel/arch
	@mkdir -p $(TARGET)/kernel/boot
	@mkdir -p $(TARGET)/kernel/lock
	@mkdir -p $(TARGET)/kernel/lib
	@mkdir -p $(TARGET)/kernel/mem
	@mkdir -p $(TARGET)/kernel/trap
	@mkdir -p $(TARGET)/kernel/proc
	@mkdir -p $(TARGET)/kernel/syscall
	@mkdir -p $(TARGET)/kernel/fs
	@mkdir -p $(TARGET)/user

# 编译规则：将汇编文件(.S)编译为目标文件(.o)
$(TARGET)/kernel/%.o: $(KernelPath)/%.S | $(TARGET)
	$(CC) $(CFLAGS) -c -o $@ $<

# 编译规则：将C文件(.c)编译为目标文件(.o)
$(TARGET)/kernel/%.o: $(KernelPath)/%.c | $(TARGET)
	$(CC) $(CFLAGS) -c -o $@ $<

# 编译用户态程序
$(TARGET)/user/initcode.o: $(UserSourceFile) | $(TARGET)
	$(CC) $(USER_CFLAGS) -c -o $@ $<

$(USER_PROGRAM_OBJS) $(USER_LIBRARY): $(TARGET)/user/%.o: src/user/%.c | $(TARGET)
	$(CC) $(USER_CFLAGS) -c -o $@ $<

$(TARGET)/user/%.elf: $(TARGET)/user/%.o $(USER_LIBRARY) user_test.ld | $(TARGET)
	$(LD) $(LDFLAGS) -T user_test.ld $(filter %.o,$^) -o $@

.PHONY: programs
programs: $(USER_PROGRAM_ELFS)

$(TARGET)/kernel/selftest.o: tests/kernel_memory.c | $(TARGET)
	$(CC) $(CFLAGS) -c -o $@ $<

$(TARGET)/kernel/fs/fs.o: tests/kernel_fs.c

# 链接生成用户程序ELF (main位于USER_BASE, 由user.ld保证)
$(ELFUser): $(UserOBJ) $(USER_LD) | $(TARGET)
	$(LD) $(LDFLAGS) -T $(USER_LD) $(UserOBJ) -o $@

# 转换成平坦二进制映像: 第一个字节就是USER_BASE处的指令
$(NakedUser): $(ELFUser)
	$(OBJCOPY) -O binary $< $@

# 转换成内核可以直接使用的数组
$(InitcodeHeader): $(NakedUser)
	cd $(dir $<) && xxd -i $(notdir $<) > $(abspath $@)

# proc.c会#include initcode.h, 因此它必须等待initcode生成完毕
$(TARGET)/kernel/proc/proc.o: $(InitcodeHeader)

# 不使用CFLAGS中的-MD，避免生成的依赖覆盖源链接脚本。
$(KERNEL_LD): kernel.ld | $(TARGET)
	$(CC) -E -P -x c $(if $(filter vf2,$(PLATFORM)),-DVISIONFIVE2) $< -o $@

$(NakedKernel): $(ELFKernel)
	$(OBJCOPY) -O binary $< $@

# 链接生成内核ELF文件
$(ELFKernel): $(KernelOBJ) $(KERNEL_LD) | $(TARGET)
	$(LD) $(LDFLAGS) -T $(KERNEL_LD) $(KernelOBJ) -o $@

# 清理目标：删除输出目录
clean:
	rm -rf target

.PHONY: check
check:
	python3 tools/test-fs.py lab9

.PHONY: check-spec
check-spec:
	python3 -B tools/check-spec.py

.PHONY: check-plus
check-plus:
	python3 -B tools/check-ramdisk.py --plus
	python3 -B tools/test-fat.py
	python3 -B tools/test-fs.py lab9-ram --plus
	python3 -B tools/test-fs.py lab9 --plus
	python3 -B tools/test-shell.py --plus --ramdisk
	python3 -B tools/test-shell.py --plus --ramdisk --four
	python3 -B tools/test-shell.py --plus

.PHONY: check-demo
check-demo:
	python3 tools/check-ramdisk.py
	python3 tools/test-fs.py lab9-ram
	python3 tools/test-shell.py --ramdisk
	python3 tools/test-shell.py
