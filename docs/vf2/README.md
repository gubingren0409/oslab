# VisionFive 2 实板实验

2026 年 12 月 30 日，我把三个实验分支编译出的内核逐一加载到同一块开发板的内存中。每次都先核对接收长度和内存 CRC32，再运行测试。结果覆盖 Lab5、Lab6 主自测和 Lab9 拓展。三者均观察到 hart 1、2、3、4 启动。

| 实验 | 板端接收字节 | 板端 CRC32 | 原始输出与结论 |
| --- | ---: | --- | --- |
| Lab5（[Gitee](https://gitee.com/gubingren0409/oslab/blob/lab-5/README.md) / [GitHub](https://github.com/gubingren0409/oslab/blob/lab-5/README.md)） | 31,328 | `ea96192e` | [启动及自测](lab5.txt)通过内存、四核映射并发、用户字符串拷贝、四核定时器与串口中断 |
| Lab6（[Gitee](https://gitee.com/gubingren0409/oslab/blob/lab-6/README.md) / [GitHub](https://github.com/gubingren0409/oslab/blob/lab-6/README.md)） | 32,096 | `6ab26c96` | [启动及自测](lab6.txt)通过子进程异常隔离、睡眠和唤醒、退出状态、四核定时器与串口中断 |
| Lab9 拓展（[Gitee](https://gitee.com/gubingren0409/oslab/blob/lab-9/docs/plus.md) / [GitHub](https://github.com/gubingren0409/oslab/blob/lab-9/docs/plus.md)） | 1,274,288 | `719b7aa7` | [启动与第一轮](plus.txt)通过七项用户态测试、四级管道、跨卷读取、校验及 FAT12 上的 ELF 装载 |

Lab5 和 Lab6 都由 hart 1 负责启动。每个 hart 均完成计时检查，设定间隔为 400,000 个时基单位。20 次计时的总差值分别为 8,023,329 和 8,015,337。串口收到字符后，记录的中断号都是 32，处理者为 hart 4。

Lab6 的 PID 3 在用户态触发了一次零地址读取异常。[Lab6 测试第 50 行](https://github.com/gubingren0409/oslab/blob/lab-6/tests/user/lab6.c#L50)明确执行这次读取，父进程检查 `wait` 得到的状态为 −1。随后可运行的子进程先结束，休眠子进程再唤醒，继续完成八次创建和回收。

## Lab9 的七项检查

| 检查 | 直接观察 |
| --- | --- |
| 写时复制 | 128 页全部共享，子进程初次统计多使用 2 个用户页。用户写 1 页，内核读文件写入 3 页，共 4 次分离。等待结束时内核页和用户页的余额差都为 0 |
| 按需文件映射 | 13,000 字节文件预留 4 页，实际触达 2 页。验证尾页补零、私有分离以及关闭、删除文件后映射仍可用 |
| 多级反馈调度 | 三个队列的计时分别为 1、2、4。CPU 工作进程降级两次，休眠唤醒提升一次 |
| 管道 | 传送 192 条记录、14,016 字节，检查 EOF、关闭和资源恢复。另由四级 Shell 管道传完 13,000 字节 |
| 文件写入 | 两个写入者追加 48 条记录、49,152 字节，检查截断及硬链接 |
| 内核线程 | 4 个工作线程完成 8 轮，文件偏移为 4，普通子进程退出码为 91，资源检查通过 |
| FAT12 与 VFS | 读取跨簇文件，检查映射、只读限制及父目录。`crc32` 返回 `120f2c9a`，`/fat/ps.elf` 从 FAT12 装载并输出进程表 |

### 连续运行与写入读回

在同一次 Lab9 启动中继续执行[重定向与两轮复测](ram-write.txt)和[四轮复测与调度压力测试](ram-stress.txt)。先从只读卷复制文本到内存盘的 `report`，追加 `complete`，读回三行，再用 `wc <report` 统计。八次读回统计始终为 3 行、9 个词、53 字节。合计七轮 `demo` 均输出 `DEMO_PASS checks=7 user_pages_restored=1`。最后的 `schedtest stress` 启动 22 个工作进程，记录到 6 次提升，结束后资源检查通过。

[十个采样点](repeats.json)的空闲用户页均为 31,046，最大连续内核块均为 512 页。内核空闲页在写入前后都为 819，保留 `report` 再运行一轮后变为 818，后续各点保持 818。这个趋势与 QEMU 缓冲页对照一致。实板没有直接读取缓冲区描述符，无法据此认定占用者或对任意负载作出无泄漏保证。

**边界**　本轮只在实板验证上述三个文件。Lab6 专项镜像、Lab9 其他启动模式和重复冷启动可靠性不在本次通过项内。Lab9 使用内存盘，断电后 `report` 会消失。跨重启持久性由 QEMU 的 VirtIO 实验另行验证，未验证开发板 SDIO 持久化。

## 复核范围

我使用 VisionFive 2 v1.3B、4 GiB 内存和原来的 TF 卡。卡上固件为 U-Boot 2021.10，设备树为 `jh7110-starfive-visionfive-2-v1.3b.dtb`。在 U-Boot 通过 YMODEM 把镜像送到内存地址 `0x40200000`，读取 SD 设备 1 的 EFI 分区 3，把设备树放到 `0x4a000000`。比较传输长度、内存 CRC32、设备树大小 58,144 字节和 CRC32 `4d9b2678` 后使用 `booti` 进入内核。`fdt_high` 只在本次启动中有效。没有刷写 SPI，没有把实验镜像写入 TF 卡，也没有保存 U-Boot 环境。

[本次实板记录](board.json)包含原会话的 SHA-256、公开段起始字节、原长度、所用二进制的 SHA-256 和板端结果。每份公开日志保留从第一条 `loady` 命令到采集结束的**连续原始字节**，不包含启动前的设备标识。接收二进制期间串口由 `sb` 独占。日志记录 U-Boot 的接收确认和内存校验，未保存二进制协议流。私有原件另存本地。公开包能复核节选、内核镜像和测试判据，无法单独复原省略的日志前缀。

### 测试中的异常与处理

- [串口诊断片段](diagnostics.json)列出失败时的实际输出和原始日志摘要。冷启动时 `mmc list` 只给出控制器编号。读取分区表后，再次核对 `sdio1@16020000: 1 (SD)`。固件的 `fdtfile` 可能只含文件名，检查器只接受指定文件名及其带 `starfive/` 前缀的形式，还会独立读取目录并检查长度、CRC32 和 FDT 头。
- 首次传完 Lab5 时，U-Boot 返回正确的文件长度，紧跟的查询只收到 `echo course_size`，没有执行内核。改为等接收结束提示，再将普通命令按每组最多 8 字节分开发送。YMODEM 保持原始二进制传输。这次失败与通过的会话分开记录。
- 一次切换到 Lab6 时，BootROM 连续两次报告 SDIO 超时并停止在 `BOOT fail`，未进入 U-Boot，未传输 Lab6。断开两处连接后冷启动成功。成功的那次在 SPL 之前也有一条超时记录。尚未证明启动问题的根因或连续重启的可靠性。

## 核对记录及重建镜像

在主分支根目录执行前两条命令，只读取 [板端记录](board.json)、[镜像构建摘要](rebuild.json)、[采样数据](repeats.json)和串口节选。第三条命令在 Ubuntu 的独立临时目录导出 `lab-5`、`lab-6`、`lab-9` 并交叉编译，逐个比对 SHA-256、CRC32 和字节数。需要包含三个实验分支的完整克隆。它不会访问串口。

```sh
python3 -B docs/vf2/verify_board.py
python3 -B docs/vf2/check_failures.py
python3 -B docs/vf2/verify_board.py --rebuild
```

`verify_board.py` 应显示三次 `VF2 PASS`、`RAM_RECHECK 7 8 22 6` 和 `VF2_LOGS_VERIFIED`。四个数依次是自测轮数、文件读回次数、压力测试的工作进程数和提升次数。`check_failures.py` 只在内存中构造 30 份不合格输入，包括缺失核心、错误 CRC、文件短读和用户页数变化。

本次实板使用 Windows 上的 CH340 和原 VMware Ubuntu。串口字节通过 SSH 在二者间转发，Ubuntu 上的 `sb` 负责传输。另附[直接使用 Linux 串口的入口](boot.py)，已用上述真实会话离线重放。直接连接 Linux 的方式未再做物理测试。仓库中不保存生成的镜像，重新构建和接线见[开发板指南](../board.md)。
