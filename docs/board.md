# VisionFive 2 复核指南

## 何时需要接板

Lab5 明确要求把任务 1–5 带到 VisionFive 2。已有当时的 4 份 Lab5 和 9 份 Lab6 实板串口记录。当前镜像应按新版本独立记录。若要在最后验收补一条新证据，优先启动 `lab5-selftest.bin`。Lab9 的内存盘 Shell 是可选展示。

Lab7–9 的默认持久性验证使用 QEMU VirtIO。该板的 Ubuntu TF 卡没有给实验确认过的独立数据分区。保持 `SDIO_FS_FIRST_SECTOR=0` 和 `SDIO_FS_SECTORS=0`。Lab9 的 RAM 镜像不会初始化板载块设备，重启丢失数据。它不能证明 SDIO 持久化。

## 两种操作方式

完成下节接线后，可以选用[串口助手](../checks/ram_boot.py)，也可以按第 2、3 节使用 minicom 手动传输。**不要让两种方式同时打开同一个串口**。助手仅适用于实验中原先使用的 VF2 v1.3B、4 GiB、原版 TF 卡、U-Boot 2021.10 与下述设备树。需 Ubuntu 上的 `python3-serial`、`psmisc` 和 `lrzsz`。串口原始记录可能含设备标识，保存在自己的实验目录内。

从主分支根目录（离线版为 `branches/master`）执行。`r` 应指向本次课程检查的 `results` 目录。每条命令单独运行，`--out` 必须指定新文件。先只接串口，启动第一条命令，看到等待冷启动的提示再接独立电源。

```sh
r=/path/to/results
python3 -B checks/ram_boot.py --port /dev/ttyUSB0 --out probe.log
```

它等待原板的倒计时，按空格进入 U-Boot，检查内存保留区、板上固件、传输命令、SD 卷和 DTB 路径，然后停在 `StarFive #`。这个步骤不加载内核。确认输出与本板一致后，使用同一串口继续。

```sh
python3 -B checks/ram_boot.py --port /dev/ttyUSB0 --resume \
  --image "$r/lab-5/vf2/lab5-selftest.bin" --out lab5-new.log
```

`--resume` 只用于已停在 U-Boot 提示符的情况。命令通过 YMODEM 把一个文件送入内存，核对传输长度、核验 CRC 及原 DTB 后再启动。助手不会保存环境变量或发出写介质命令。任何条件不符就保留日志停下，不要手工放过检查。切换实验内核前先按第 4 节安全断电，换用 `lab-6/vf2/lab6-selftest.bin` 或 `lab-9/vf2/lab9-plus.bin` 和新日志名。冷启动时去掉 `--resume`，依旧等助手提示后再给板供电。

## 1　接线前完全断电

先拔掉开发板 Type-C 电源和电脑上的 USB 转串口。沿用之前可启动的 VF2 v1.3B、4 GB 和原 TF 卡。不要刷卡、更新 SPI 或移动分区。

1. 以板面印字为准。原卡使用 SDIO 直启，`RGPIO_1=0/L`、`RGPIO_0=1/H`。按旧照片中排针朝上的方向，1 号白块在右，2 号在左。方向变化时只对照 L、H 和板载表格。[StarFive 启动拨码表](https://doc-en.rvspace.org/VisionFive2/Quick_Start_Guide/VisionFive2_SDK_QSG/boot_mode_settings.html)
2. 使用 3.3 V TTL 串口模块，确认信号电平。只接下表三线，禁止把 VCC、5 V 或 3V3 供电脚接到串口模块。引脚按白色三角标记的 1 脚开始，另一排依次是 2、4、6、8、10。[Ubuntu 的 VF2 接线表](https://ubuntu.com/hardware/docs/boards/how-to/ubuntu_supported/starfive-visionfive-2/)

| 板上物理针脚 | 接 USB 串口模块 |
| --- | --- |
| 6，GND | GND |
| 8，开发板 TX | RXD |
| 10，开发板 RX | TXD |

## 2　先开串口，最后供电

将 USB 转串口接电脑，在 VMware 的可移动设备菜单将该 USB 串口连接到原 Ubuntu 虚拟机。Ubuntu 中执行以下命令。若设备名不同，请替换 `ttyUSB0`，避免两个串口终端同时占用设备。

```sh
ls -l /dev/serial/by-id/
ls -l /dev/ttyUSB* /dev/ttyACM* 2>/dev/null
log=$(mktemp "$HOME/vf2-lab5.XXXXXXXX")
echo "$log"
minicom -o -D /dev/ttyUSB0 -b 115200 -C "$log"
```

用 `Ctrl+A` 后按 `O` 查看串口配置，选 115200、8N1、硬件和软件流控均关闭。无需保存全局配置。最后用独立 5 V / 3 A Type-C 供电。[StarFive 供电说明](https://doc-en.rvspace.org/VisionFive2/FAQ/VisionFive_2/power.html)

在 U-Boot 倒计时按空格，停到 `StarFive #` 或 `=>`。**初次配合只需做到这里**，保留终端和日志。若已进 Ubuntu，正常关机后再进行下一次冷启动，不要在写卡过程中直接断电。若只有 `BOOT fail`，记录完整输出，确认上电顺序和拨码后再冷启，勿改写固件。

## 3　确认平台，再选择仅驻留 RAM 的启动

先用下列只读命令检查设备和命令支持。

```text
version
bdinfo
mmc list
help loady
help booti
```

只有在板卡和内存布局与历史记录一致、`loady` 可用、镜像头已检查时才继续。原板 DRAM 从 `0x40000000` 开始，内核区为 `[0x40200000,0x48200000)`，DTB 放在 `0x4a000000`。请确认两段均未占用当前 U-Boot 和固件保留区。本机 Ubuntu 已检查具备 minicom 与 sb。U-Boot 的编译选项要等接板后确认。[U-Boot loady](https://docs.u-boot.org/en/latest/usage/cmd/loady.html)

从 `python3 verify.py --out results 5 6 9` 的输出或审核包的 `results` 选择一个二进制。随附 `images.json` 保存当前构建的 SHA-256、字节数、十六进制长度 `length_hex` 和 CRC32。不要用旧日志的校验值核对新内核。

| 相对 results 的路径 | 预期 |
| --- | --- |
| `lab-5/vf2/lab5-selftest.bin` | Lab5 内存、用户态、四核定时与串口 |
| `lab-6/vf2/lab6-selftest.bin` | 进程复制、睡眠与等待 |
| `lab-9/vf2/lab9-ram.bin` | 内存盘上的四个课程程序及扩展检查 |
| `lab-9/vf2/lab9-shell.bin` | `oslab$` 交互命令行 |
| `lab-9/vf2/lab9-plus.bin` | 写时复制、反馈调度、管道、内核线程、文件映射与 FAT12 |

确认支持 YMODEM 后，在 U-Boot 里执行 `loady 0x40200000`。在 minicom 按 `Ctrl+A` 后按 `S`，选择 ymodem 和一个 bin 文件。传送结束核对实际字节数，执行 `crc32 0x40200000 ${filesize}`，与这一个文件的清单比对。若传输长度含填充或校验不一致，先停下排查。若没有 loady，也先停下，不要改为写 TF 卡。

下面是历史同一块板上的设备树位置。先核对 `part list mmc 1` 和 `ls mmc 1:3 /dtbs/6.12.5-starfive/starfive/`，确认介质、分区和文件仍匹配。与原卡不同则不能套用。

```text
load mmc 1:3 0x4a000000 /dtbs/6.12.5-starfive/starfive/jh7110-starfive-visionfive-2-v1.3b.dtb
crc32 0x4a000000 ${filesize}
fdt addr 0x4a000000
fdt header
```

旧卡上述 DTB 为 58,144 字节，CRC32 为 `4d9b2678`。确认加载成功、文件和头部都吻合后，可复用原板仅本次启动的命令。`fdt_high` 只在 RAM 里临时设置，全程不用 `saveenv`。[U-Boot booti](https://docs.u-boot.org/en/latest/usage/cmd/booti.html)

```text
setenv fdt_high 0xffffffffffffffff
booti 0x40200000 - 0x4a000000
```

## 4　判定和收尾

Lab5 或 Lab6 SELFTEST 要看 1、2、3、4 四个物理 hart 各启动一次、内存测试、四核 mmap、相应的用户程序标记和每核定时器。等 `TIMER_SELFTEST_PASS` 后输入大写 `A`，应看到 `UART_SELFTEST_PASS irq=32`。不要在这之前把串口断开。每次启动只录一份日志。退出 minicom 后可用下列命令核对当前镜像的 CRC、启动核、tick 和 IRQ。此工具只读取本地文件。

```sh
python3 checks/board.py results/lab-5/vf2/lab5-selftest.bin "$log"
```

对于 `lab9-plus.bin`，助手在进入 Shell 后自动依次发送下列五条命令。手动操作时也必须在每个新提示符后再输入一条。保持当前目录为根目录，最后等待 Shell 提示符重新出现。

```text
demo
cat abcd.txt|cat|cat|wc
cat /fat/docs/note.txt|wc
crc32 /fat/docs/chain.txt
/fat/ps.elf
```

可用 `python3 -B checks/board.py "$r/lab-9/vf2/lab9-plus.bin" lab9-new.log` 离线复核。脚本检查 U-Boot 记录的内核范围和 CRC、四个硬件 hart、内存盘与 FAT12 挂载、七个子程序的通过标志和后四条命令的实际结果。一个日志只对应一次启动。串口回环、QEMU 以及单独的构建记录都不能代替实板测试。

若是实验内核，等所有验收消息完成。在仅运行内存镜像且无介质写入时，先拔 Type-C，再拔 USB 串口。若已恢复板载 Ubuntu，先在板端正常执行 `sudo poweroff` 并等关机完成。两端断电后再拔线或拨动开关。历史 TF 直启曾出现过偶发 BootROM 读卡失败，不依赖自动复位完成连续切换。
