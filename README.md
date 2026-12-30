# 华东师范大学操作系统实验 · RISC-V 教学内核

谷秉仁　|　2026 秋　|　Lab0–Lab9

项目从两个 hart 分别进入 S 态开始，逐步实现分页、中断、用户进程、抢占调度和磁盘文件系统。最终版本可以从文件系统加载用户 ELF，用 fork、exec 和 wait 执行课程程序。交互式 Shell 独立启动，便于观察文件、目录、硬链接和子进程。

`master` 与 `main` 都提供本索引、[Lab0 报告](docs/lab0-report.md)和复核脚本。各阶段的源码、设计和实验报告在对应的 `lab-N` 分支。课程任务仓库见 [ECNU OSLab 2026](https://gitee.com/christinaaa/ecnu-oslab-2026-task)。

## 在原 Ubuntu 虚拟机复核

从包含全部分支的 Git 克隆中执行下列命令。离线版可以直接进入 `branches/master` 执行，保持其与 `lab-1` 到 `lab-9` 同级。

```sh
python3 verify.py --boot-only
python3 verify.py 9
python3 verify.py
```

三条命令相互独立。第一条做全阶段启动和 GDB 检查，第二条只查 Lab9，第三条跑全部课程回归。每次默认生成新的结果目录。可加 `--out 路径` 指向尚不存在的目录。输出 `results.json`、各阶段源码校验表、构建记录、串口日志和 GDB 断点记录。原分支和已有镜像不用切换或清理。

使用 VMware Ubuntu 22.04.5、GNU Make 4.3、GCC 11.4、Binutils 2.38、QEMU 5.1.0、gdb-multiarch 12.1、Python 3.10、Git、tar、xxd 和主机 gcc。工具链前缀为 `riscv64-linux-gnu-`。请使用本地 ext4 路径。Lab7 起使用稀疏镜像，逻辑大小与实际硬盘占用不同。不要用 `python3 -O` 关闭断言。

完整检查还会编译 Lab1 的 UEFI 应用。若要实际从 U-Boot 加载，先按 `lab-1` 报告准备 `u-boot-qemu` 中的 RV64 S 态固件、`mtools` 和 `sgdisk`。执行 `python3 verify.py --uboot "$fw" 1`，去掉末尾的 `1` 可运行全部实验。`results.json` 单列 `efi`，不提供固件时只记 `BUILD_ONLY`。Lab2 选做实验随完整检查自动在单核、双核运行。

在提供 PyYAML 的 Ubuntu 上，Lab9 完整检查还会调用 `make check-spec`。它按规格检查源码归属、预处理后的用户头文件和五个内核 ELF 中实际链接的系统调用表。输出见 `lab-9/target/spec/slots.json`。没有 PyYAML 时将明确标记该附加项未运行，课程启动与用户程序验证仍会执行。

## 按阶段查看

| 分支与报告 | 核心内容 | 复核重点 |
| --- | --- | --- |
| [lab-1](https://gitee.com/gubingren0409/oslab/tree/lab-1) | M 态启动、串口、锁 | 双核累加 200 万次、并行输出、DTB 和 UEFI 启动 |
| [lab-2](https://gitee.com/gubingren0409/oslab/tree/lab-2) | 双页池和 Sv39 | 1,024 页回收、权限、伙伴分配器、堆和大页拆分 |
| [lab-3](https://gitee.com/gubingren0409/oslab/tree/lab-3) | Trap、PLIC、SBI TIME | 串口编辑、两种时钟间隔、内核异常 |
| [lab-4](https://gitee.com/gubingren0409/oslab/tree/lab-4) | 首个用户进程 | 两次 ecall、非法用户访问、页表分配回滚 |
| [lab-5](https://gitee.com/gubingren0409/oslab/tree/lab-5) | 用户复制、栈、堆和 mmap | 双核内存自测、计时、UART、VF2 历史日志 |
| [lab-6](https://gitee.com/gubingren0409/oslab/tree/lab-6) | 抢占、睡眠与进程回收 | 单双核父子进程、槽位、睡眠锁与首进程退出 |
| [lab-7](https://gitee.com/gubingren0409/oslab/tree/lab-7) | VirtIO、块缓存、位图 | 五次位图和六次链表快照、边界及并发中断 |
| [lab-8](https://gitee.com/gubingren0409/oslab/tree/lab-8) | inode、分级索引和目录树 | 全量读回 174,940,000 字节、空间不足及目录回收 |
| [lab-9](https://gitee.com/gubingren0409/oslab/tree/lab-9) | 设备、文件、ELF 和 Shell | 默认四个测试、交错关闭、切换核数重启和镜像审计 |

[统一入口](verify.py)按提交导出分支，临时注入的负例只存在于测试副本。Lab1 课后对照不编入正式内核。Lab2、Lab3 的预期 panic 在专门的负例中核对原因，普通启动出现 panic 会失败。Lab4 起可查阅各分支的 `spec/design.yaml` 和 `spec/modules/`。

## Lab9 现场演示

在单独的 `lab-9` 检出目录中运行 `make -j4 run`，先输入 `hello`，随后按提示分别输入 `Hello`、`Guess who I am`、`How many free memory left` 和 `Good job`。应看到四个 `COURSE_TEST_*_PASS` 和最终 `LAB9_PASS`。

若希望每次都从干净镜像开始，可改用 `make -j4 run RAMDISK=1`。执行 `make -j4 shell RAMDISK=1` 则进入用户态 Shell。完整演示见该分支的 `docs/demo.md`。离开 QEMU 依次按 `Ctrl+A`、`X`。

### 用一次 Shell 会话观察多个内核模块

在 `lab-9` 执行 `make present`。它会启动新的 QEMU，从用户态依次执行写时复制、按需文件映射、反馈调度、管道、文件并发、内核线程和 FAT12 测试，再跨文件系统复制数据。演示脚本在串口输出中逐项核对结果，出现异常立即退出。`make showcase` 保留命令行供手动操作，`make present CPUNUM=4` 可用四核复现。`lab-9/docs/plus.md` 记录实现、实验条件和观测数据。

`python3 verify.py 9` 包括基础内核、拓展内核及其对照实验。主机 gcc 需支持 AddressSanitizer 和 UndefinedBehaviorSanitizer。检测到 `dosfstools` 与 `mtools` 后，还会对照外部 FAT 工具双向读盘。缺少这些工具时日志会明确说明该项未运行。普通构建只用 Python 生成 FAT12 示例卷。

## 开发板与证据范围

Lab5 要求在 VisionFive 2 上执行相应任务。Lab5、Lab6 分支分别保存 4 份和 9 份历史串口原文，可用完整 Git 克隆执行 `python3 checks/history.py --out vf2-rebuilt.json`，逐一比对原始提交重建的 6 个二进制与记录中的 SHA-256、CRC32。

当前构建的 VF2 文件完成静态检查后保存在结果目录内。`results.json` 的 PASS 只涵盖本次选择的构建、仿真和离线检查。它不代表新内核已在开发板启动。实板连接、只在内存中加载及判定方法见[开发板指南](docs/board.md)。Lab7–9 未验证真实 SDIO 分区读写，Lab9 的内存盘不会保存更改。
