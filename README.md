# Lab1 实验报告：机器启动与多核同步

- 学生：谷秉仁
- 实验分支：`lab-1`
- 课程框架：`course/lab1@e1f2efd5`
- 完成状态：核心目标与课后并发实验已完成

## 验收入口

以下命令从 Ubuntu 中的 `lab-1` 根目录执行。整体验收从主分支运行 `python3 verify.py 1`，结果保存在自动创建的独立目录。

默认运行 `make -j4 run`，两个 hart 应各打印一次启动消息。统一脚本在一次性副本中执行课后的并行累加和打印实验。加锁路径必须得到 2,000,000，32 条带编号的输出必须逐条完整。无锁对照只记录实测值，调度恰好串行时也可能得到正确结果。

### 进阶实验 · 启动参数与设备树

`make -j4 run DTB=1 CPUNUM=1 MEM=96M` 会在启动行之前打印 `DTB cpu_nodes=1 ram=0x0000000080000000 size=96MiB uart=0x0000000010000000`。改为 `CPUNUM=2 MEM=192M`，核数和容量分别变为 2 和 192。这两种配置和默认双核 128 MiB 均已实际启动。

[入口汇编](src/kernel/boot/entry.S)保留 QEMU 交给内核的 `a1`。hart 0 在 M 态解析 DTB，将 CPU 节点数、内存区和串口基址复制到 [BootInfo](src/kernel/boot/bootinfo.h)。S 态只读这些数值。解析器按[扁平设备树格式](https://devicetree-specification.readthedocs.io/en/stable/flattened-format.html)处理大端整数和四字节对齐。

[实现](src/kernel/boot/bootinfo.c)只针对本实验 QEMU virt 的单一内存区、两格地址和两格长度。统计的是设备树中的 CPU 节点，未实现禁用核过滤、保留内存分配或通用总线地址转换。启动栈仍预留两个槽，UART 驱动沿用课程地址。默认内核不编入解析器。

[课程说明与示例](docs/course/lab1.md)单独存放，报告中的记录来自本实验运行。

## 1. 实验目标

1. 让 QEMU `virt` 上的两个 hart 从 M-mode 启动并进入 S-mode 的 `main`。
2. 基于 UART 实现内核格式化输出。
3. 实现可嵌套关中断与多核自旋锁，使一次 `printf` 完整占有串口。
4. 通过并行累加和并行输出实验，观察竞态与锁粒度的影响。

## 2. 实验环境

| 项目 | 配置 |
| --- | --- |
| 虚拟化 | VMware Workstation Pro 17 |
| 操作系统 | Ubuntu 22.04.5 LTS |
| 交叉编译器 | `riscv64-linux-gnu-gcc` 11.4.0 |
| 模拟器 | QEMU 5.1.0，`virt`，`-bios none`，128 MiB，2 hart |
| 调试器 | GDB multiarch 12.1 |
| 内核入口 | `0x80000000` |

所有命令从本分支根目录执行。构建、QEMU 与 GDB 均在 VMware Ubuntu 中完成。

## 3. 实现与关键设计

### 3.1 启动路径

```text
QEMU reset ROM
  -> _entry（M-mode，为每个 hart 设置独立栈）
  -> start（保存 hart ID 并配置 M-mode CSR）
  -> mret（M-mode -> S-mode）
  -> main
```

`start` 把 `mhartid` 保存到 `tp`，设置 `mstatus.MPP=S` 与 `mepc=main`，完成异常和
中断委托，并通过 PMP 允许 S-mode 访问 QEMU 内存与 MMIO。CPU 0 初始化打印资源后，
通过内存屏障发布状态，CPU 1 等待状态后才使用 UART。

### 3.2 `printf` 与 UART

`printf` 支持 `%d`、`%p`、`%x`、`%c`、`%s` 和 `%%`，并处理 `INT32_MIN`、空字符串指针、
未知格式和末尾单独 `%`。`printf` 在一次调用开始时获取 `print_lk`，在整个格式字符串
输出完成后释放，避免两个 hart 字符级交错。`panic` 直接使用 UART，避免持有打印锁时
再次获锁导致死锁。

### 3.3 自旋锁

`push_off`/`pop_off` 按嵌套层数关闭和恢复本 hart 中断。加锁用原子交换竞争
`locked`，成功后记录持有者；解锁前检查持有者，并用内存屏障保证临界区读写顺序。
反汇编中可见 `amoswap.w.aq`、`fence` 和原子释放指令。

## 4. 初次实验记录与复现方法

生产内核复现命令：

```bash
make clean && make build
riscv64-linux-gnu-readelf -h target/kernel/kernel-qemu.elf
make run
```

| 检查 | 实际结果 |
| --- | --- |
| `-Wall -Werror` 干净构建 | 通过 |
| ELF 入口 | `0x80000000` |
| 双 hart QEMU | 输出 CPU 0 和 CPU 1 启动信息 |
| GDB | 命中 `main`；用 nm 取得本次符号地址，与断点时的 PC 核对 |

格式边界临时测试输出：

```text
FORMAT d=-2147483648 p=2a x=0x0000000000001234 c=Z s=ok null=(null) percent=% unknown=%q
TRAIL=%
```

两个 hart 各执行 1,000,000 次无锁 `sum++`，两次实测结果为：

```text
UNLOCKED sum=1108750 expected=2000000
UNLOCKED sum=1136845 expected=2000000
```

丢失更新说明 `volatile` 不能使“读取—加一—写回”成为原子操作。随后让两个 hart
各执行 10,000 次带锁累加，得到：

```text
LOCK sum=20000 expected=20000
```

临时移除 `printf` 外层锁后，并行输出出现字符级交错：

```text
CCPU1-BBBBBBPU0-AAAAAAAAAABBBBBBBBBBBBBBBBBBBBBBBBBAAAAABBBBB...
```

恢复锁后，每行均保持完整，但不强制不同 CPU 整行之间的顺序。上述临时实验代码
已从最终内核移除。

GDB 调试时，一个终端执行 `make debug`，另一个终端执行：

```bash
gdb-multiarch -q -nx -x .gdbinit
(gdb) break main
(gdb) continue
```

## 5. 理解、与 Lab0 的关系及当前边界

Lab0 确认了交叉编译、QEMU 与 GDB 工具链可用；Lab1 在该环境中建立了自有内核的
启动、输出与同步基础。细粒度锁能提供更多并发交错机会，但频繁原子操作开销更高；
粗粒度锁开销较小，但会让两个 hart 更接近串行执行。

当前内核还没有安装 S-mode trap vector，意外异常没有完整处理路径。`-bios none`
与 M-mode 入口也只面向 QEMU；VisionFive 2 需要从 OpenSBI 的 S-mode 入口启动，
不能直接复用该路径。

## 6. 结论

Lab1 已完成双 hart 启动、UART 格式化输出与自旋锁，并通过对照实验说明了竞态、
临界区和锁粒度的作用。完整实现记录见 [`docs/lab1.md`](docs/lab1.md)，早期课程发布情况见
[`docs/course-release-status.md`](docs/course-release-status.md)。
