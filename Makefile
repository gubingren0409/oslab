.DEFAULT_GOAL := build
# 引入通用配置文件
include common.mk

# 配置CPU核心数量
CPUNUM ?= 2
# 定义目标文件输出目录
TARGET = target
ifeq ($(CPUNUM),1)
TARGET := $(TARGET)/hart1
CFLAGS += -DNCPU=1
else ifneq ($(CPUNUM),2)
$(error Lab2 supports CPUNUM=1 or CPUNUM=2)
endif
ifeq ($(BUDDY),1)
TARGET := $(TARGET)/buddy
CFLAGS += -DLAB2_BUDDY
endif
# 定义各模块路径
KernelPath = src/kernel
UserPath = src/user
# 内核链接脚本
KERNEL_LD  = kernel.ld
# 定义内核目标文件路径
ELFKernel = $(TARGET)/kernel/kernel-qemu.elf
NakedKernel = $(TARGET)/kernel/kernel-qemu.bin

# 收集内核源代码文件（.c和.S汇编文件）
KernelSourceFile = $(wildcard $(KernelPath)/*.c) $(wildcard $(KernelPath)/*.S)
KernelSourceFile += $(wildcard $(KernelPath)/*/*.c) $(wildcard $(KernelPath)/*/*.S)
ifneq ($(BUDDY),1)
KernelSourceFile := $(filter-out $(KernelPath)/mem/buddy.c $(KernelPath)/mem/heap.c,$(KernelSourceFile))
endif
# 收集用户态源代码文件
UserSourceFile = $(wildcard $(UserPath)/*.c)

# 生成目标文件（.o）路径列表
KernelOBJ = $(patsubst $(KernelPath)/%.S, $(TARGET)/kernel/%.o, $(filter %.S, $(KernelSourceFile)))
KernelOBJ += $(patsubst $(KernelPath)/%.c, $(TARGET)/kernel/%.o, $(filter %.c, $(KernelSourceFile)))
UserOBJ = $(patsubst $(UserPath)/%.c, $(TARGET)/user/%.o, $(filter %.c, $(UserSourceFile)))

ifeq ($(BUDDY),1)
KernelOBJ += $(addprefix $(TARGET)/tests/,buddy.o large.o heap.o)
$(TARGET)/tests/%.o: tests/%.c | $(TARGET)
	$(CC) $(CFLAGS) -c -o $@ $<
endif

# QEMU模拟器配置
QEMU     = qemu-system-riscv64  # 指定QEMU程序
QEMUOPTS = -machine virt -bios default -kernel $(ELFKernel)  # 使用OpenSBI启动S-mode内核
QEMUOPTS += -m 130M -smp $(CPUNUM) -nographic  # 物理内存从0x80000000到0x88200000

# 调试相关配置
GDBPORT = $(shell expr `id -u` % 5000 + 25000)  # 动态计算GDB端口号
# 根据QEMU版本选择合适的GDB调试参数
QEMUGDB = $(shell if $(QEMU) -help | grep -q '^-gdb'; \
	then echo "-gdb tcp::$(GDBPORT)"; \
	else echo "-s -p $(GDBPORT)"; fi)

-include $(KernelOBJ:.o=.d) $(UserOBJ:.o=.d)

# 生成GDB初始化文件
.gdbinit: .gdbinit.tmpl-riscv
	sed "s/:1234/:$(GDBPORT)/" < $^ > $@

.PHONY: build run debug
# 运行目标：先构建再启动QEMU
run: build
	$(QEMU) $(QEMUOPTS)

# 调试目标：启动带GDB调试的QEMU
debug: build .gdbinit
	$(QEMU) $(QEMUOPTS) -S $(QEMUGDB)

# 构建目标：创建输出目录并编译内核
build: $(TARGET) $(ELFKernel)

# 所有对象都要等到目录就绪。即使 target 已存在，也要补全缺少的子目录。
.PHONY: $(TARGET)
$(TARGET):
	@mkdir -p $(sort $(dir $(KernelOBJ) $(UserOBJ)))

# 编译规则：将汇编文件(.S)编译为目标文件(.o)
$(TARGET)/kernel/%.o: $(KernelPath)/%.S | $(TARGET)
	$(CC) $(CFLAGS) -c -o $@ $<

# 编译规则：将C文件(.c)编译为目标文件(.o)
$(TARGET)/kernel/%.o: $(KernelPath)/%.c | $(TARGET)
	$(CC) $(CFLAGS) -c -o $@ $<

# 编译用户态程序
$(TARGET)/user/%.o: $(UserPath)/%.c | $(TARGET)
	$(CC) $(CFLAGS) -c -o $@ $<

# 链接生成内核ELF文件
$(ELFKernel): $(KernelOBJ) $(UserOBJ) $(KERNEL_LD)
	$(LD) $(LDFLAGS) -T $(KERNEL_LD) $(KernelOBJ) $(UserOBJ) -o $@

# 清理目标：删除输出目录
.PHONY: clean
clean:
	rm -rf target

.PHONY: print-target
print-target:
	@echo $(TARGET)
