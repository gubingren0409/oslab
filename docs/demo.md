# Lab9 现场演示

本页命令从 `lab-9` 分支根目录执行。推荐用原 VMware Ubuntu 22.04.5 的本地文件系统，编译器为 riscv64-linux-gnu-gcc 11.4，QEMU 版本为 5.1。宿主机无需安装另一套工具链。

## 1　先运行课程规定的四个用户程序

```sh
make -j4 run RAMDISK=1
```

等 `INPUT:` 出现后逐行输入第一行。其余四行分别在 `Q1` 至 `Q4` 的提示后输入。大小写和空格有意义。

```text
hello
Hello
Guess who I am
How many free memory left
Good job
```

| 应该看到什么 | 它说明什么 |
| --- | --- |
| `get 4 argument:` 及 `111`、`222`、`333` | [初始程序](../tests/user/lab9.c)的子进程通过 [exec](../src/kernel/proc/exec.c) 收到参数 |
| `OUTPUT: hello` 和 `ERROR: hello` | test_1 分别写标准输出和标准错误，设备会为后者加前缀 |
| `COURSE_TEST_2_PASS` | 打开、复制描述符、写入、定位和读回成功 |
| `COURSE_TEST_3_PASS` | 多级目录、当前工作目录和硬链接操作完成 |
| `Hi, I am gpt0!` 和 `COURSE_TEST_4_PASS` | 通过设备文件与内核通信。可用页数由内核在运行时统计 |
| `LAB9_REMOVED_CWD_PASS`、`LAB9_EDGE_PASS` | 已删除目录不能再收容新文件，其他错误返回和资源复用检查通过 |
| `LAB9_ELF_PASS` | 两个子进程分别触发一次代码页写错误和一次旧映射读错误，父进程核对了这两次退出 |
| `LAB9_LAST_CLOSE_PASS rounds=8`、`LAB9_FS_PASS`、`LAB9_PASS` | 并发文件访问和最后关闭检查完成，父进程收齐退出结果 |

原课程 test_1 会连同提示字符串的结尾零字节一起写出，因此原始日志中冒号后有不可见字符。若看到内核 `panic` 或 `_FAIL`，应保存整段输出。只出现前四个通过标记还不能说明扩展检查完成。

退出 QEMU 时依次按 `Ctrl+A`、`X`。若正在 Shell 内先输入 `exit`。内核会保留首进程退出状态，QEMU 要由操作者关闭。

## 2　展示用户态 Shell 和硬链接

```sh
make -j4 shell RAMDISK=1
```

看到 `oslab$` 后依次输入以下命令。遇到 `INPUT:` 时输入 `result`。

```text
pwd
ls
mkdir notes
cd notes
write before 'hello world'
append before next
ln before after
stat after
rm before
stat after
cat after
cd /
/test_1 red "blue sky"
result
exit
```

`stat` 显示同一个 inode 的硬链接数从 2 变为 1，文件大小仍为 17。`cat after` 输出两行文本。`/test_1` 会收到三个参数，带空格的 `blue sky` 保留为一项。看到 `exit 0` 说明父进程已完成 wait，最后的 `exit` 用于退出 Shell。

[Shell](../src/user/sh.c)是磁盘中的用户 ELF。`cd` 在 Shell 进程内执行，当前目录因此能跨命令保留。外部命令使用给定路径执行，无 PATH 搜索。`write` 只向新文件或空文件写入，`append` 先移动到当前文件末尾。支持单引号和双引号包住整个参数。暂未实现管道、重定向、作业控制和通配符。

## 3　证明重启后仍能读到数据

`RAMDISK=1` 每次启动恢复初始镜像，仅适合重复演示。持久性验收使用 VirtIO。以下两条自动命令在新镜像中操作，读回时切换核数。

```sh
make check
python3 tools/test-shell.py
```

需要手动演示，可在同一 Ubuntu 终端运行以下命令。磁盘使用独立的 ext4 临时目录，不与默认测试共享。

```sh
demo=$(mktemp -d "$HOME/oslab-demo.XXXXXXXX")
make -j4 shell CPUNUM=1 DISKIMG="$demo/fs.img"
```

第一次输入 `write hello 'saved on disk'`、`cat hello`、`exit`，然后依次按 `Ctrl+A`、`X`。在同一终端再次运行下列命令。

```sh
make -j4 shell CPUNUM=2 DISKIMG="$demo/fs.img"
```

输入 `cat hello`，应输出 `saved on disk`。自动测试还会检查可达 inode、硬链接计数、所有索引及数据块、位图和 ELF 文件字节。这里覆盖正常写入后的冷启动，未验证突发断电恢复。

## 4　存储方式与边界

| 命令 | 存储 | 用途 |
| --- | --- | --- |
| `make run` | 按目标目录保存的 VirtIO 稀疏磁盘 | 原课程入口 |
| `make shell` | 独立的 Shell 磁盘 | 日常交互，重启保留数据 |
| `make check-demo` | 独立检查两种镜像和两种 Shell | 验收扩展能力 |
| `make build PLATFORM=vf2 RAMDISK=1 TEST=shell` | 内核中嵌入的易失镜像 | 只构建，需另行上板 |
| `make build PLATFORM=vf2 RAMDISK=1 TEST=shell PLUS=1` | 拓展内存盘与只读 FAT12 | [实板四核通过](vf2/plus.txt) |

课程默认磁盘的数据区逻辑大小为 5 GiB。请在支持稀疏文件的 Linux 本地文件系统运行。已有镜像由 mkfs 保留，更新用户 ELF 后请用新的 `DISKIMG` 路径。`make clean` 会移除 target 下的本地磁盘，需要保留的数据应放到独立路径。原板的 Ubuntu TF 卡不可作为实验数据盘直接初始化。
