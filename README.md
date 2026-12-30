# Lab2 实验报告：物理内存与内核虚拟内存

- 学生：谷秉仁
- 实验分支：`lab-2`
- 课程框架：`course/lab2@79b9ad32`
- 完成状态：必做内容已完成并通过验证

## 验收入口

以下命令从 Ubuntu 中的 `lab-2` 根目录执行。整体验收从主分支运行 `python3 verify.py 2`，结果保存在自动创建的独立目录。

`make -j4 run` 默认以双核启动。统一脚本在独立副本中覆盖 1,024 个内核页的并发取还、10 个用户页复用清零、重复释放、两种页池耗尽以及页表映射。预期失败用例必须命中相应错误原因。正常启动不应出现 panic。

### 进阶实验 · 连续物理页

`make -j4 run BUDDY=1 CPUNUM=1` 和 `make -j4 run BUDDY=1 CPUNUM=2` 启用[伙伴分配器](src/kernel/mem/buddy.c)。两种构建都只从原用户页池末尾划出 2 MiB，普通内核页表仍由原来的单页分配器管理。关闭该选项时整段内存仍归原分配器。

二叉树从下标 1 开始，1,024 字节记录各子树能提供的最大连续块。分配沿树向下查找，自旋锁内标记所有权，解锁后清零。释放检查地址、阶数和占用状态，再沿父链合并。原链表无需独立树，适合单页请求。伙伴分配器能保证连续性，申请 3 页时需要取 4 页，会多占用 1 页。

[验证程序](tests/buddy.c)先占满 512 页并隔页释放。空闲 256 页时仍不能分配连续两页。补齐其余页后必须重新得到一个完整的 2 MiB 块。单核 256 轮、双核共 512 轮混合分配均检查对齐、清零、所有权与最终恢复。错误阶数、未对齐和重复释放必须拒绝。

### 进阶实验 · 小对象分配与 2 MiB 页

这两项共用 `BUDDY=1` 的独立实验区，默认内核仍只用 4 KiB 页。命令与上一节相同。

[内核堆](src/kernel/mem/heap.c)按 64、128、256、512 和 1,024 字节分组。每页起始 16 字节保存链和位图，最小对象按 16 字节对齐，一页可装 63 个 64 字节对象。最后一个对象释放后，整页交还伙伴分配器。大小为 0、超过 1,024 字节或池已耗尽时返回 `NULL`。只允许归还仍在使用的对象首地址。[测试](tests/heap.c)将 512 页全部用于 1,024 字节对象，成功获得 1,536 个，再申请时失败。单、双核分别交错申请 1,280 和 2,560 次，最后仍能申请整个 2 MiB 块。

[大页实验](tests/large.c)在启动核已启用分页且还没有唤醒从核时运行。[页表操作](src/kernel/mem/kvm.c)把 2 MiB 连续块同时映射到临时地址 `0x40000000`。除已有根页表外，只需一张一级表。拆分成 512 个 4 KiB 叶项则需要再增加一张零级表。先填好子表，撤下原叶项并刷新 TLB，再发布非叶项并再次刷新。遍历不会把大页数据当作下级表。

验证会读写全部 512 页，单独撤下编号 256，核对两侧内容，并把 256 暂时指向 257。写入 256 后必须能从 257 读到相同值，原 256 的物理内容仍保持不变。最后撤下整个别名，回收两张页表并按原阶数归还内存。操作只涉及本地 TLB，未扩展到多 hart 同时修改活动页表，未实现 1 GiB 页和自动合并。

[课程说明与示例](docs/course/lab2.md)单独存放，报告中的记录来自本实验运行。

## 1. 实验目标

1. 使用 OpenSBI 从 S-mode 启动内核，通过 SBI HSM 启动其余 hart。
2. 把可分配物理内存按 4 KiB 页划分为内核池和用户池，实现并发安全的分配与回收。
3. 实现 Sv39 三级页表的遍历、映射、重映射和解除映射。
4. 建立内核等值映射，并让每个 hart 分别启用分页。

## 2. 实验环境

| 项目 | 配置 |
| --- | --- |
| 虚拟化 | VMware Workstation Pro 17 |
| 操作系统 | Ubuntu 22.04.5 LTS |
| 交叉编译器 | `riscv64-linux-gnu-gcc` 11.4.0 |
| 模拟器 | QEMU 5.1.0，`virt`，2 hart，130 MiB RAM |
| 固件 | OpenSBI 0.7，`-bios default` |
| 调试器 | GDB multiarch 12.1 |
| 内核入口 | `0x80200000` |

所有命令从本分支根目录执行，构建、QEMU 和 GDB 均在 VMware Ubuntu 内完成。

## 3. 实现与关键设计

### 3.1 OpenSBI 启动与前序成果兼容

本分支从已完成的 `lab-1` 创建，仅选择性导入 Lab2 框架，因此保留了
Lab1 中已验证的 UART、`printf` 和自旋锁。新启动路径为：

```text
OpenSBI (M-mode)
  -> _entry (S-mode)
  -> start（将 a0 中的 hart ID 保存到 tp）
  -> main
```

OpenSBI 选择的启动 hart 不一定是 hart 0。`main` 通过原子 CAS 让首个进入的 hart
成为唯一初始化者，再用 SBI HSM 启动其余 hart。每个 hart 都执行
`kvm_inithart()`，写入 `satp` 并刷新 TLB。

### 3.2 物理页分配

- 页大小为 4096 字节。
- `ALLOC_BEGIN` 开始的前 1024 页属于内核池，其余直到 `ALLOC_END=0x88200000`
  属于用户池。
- 两个页池各自使用空闲链表、可分配页计数和自旋锁。
- `pmem_alloc()` 在锁内摘除页面，返回前清零整页；耗尽时 `panic`。
- `pmem_free()` 检查页对齐、页池范围和重复释放，然后在锁内回链。

### 3.3 Sv39 与内核页表

`vm_getpte()` 按 VPN[2]、VPN[1]、VPN[0] 遍历页表，需要时从内核页池申请并清零
中间页表。`vm_mappages()` 支持非整页长度和已有叶 PTE 的重映射；
`vm_unmappages()` 清除叶 PTE，并可选将用户物理页归还页池。

| 区域 | 映射 | 权限 |
| --- | --- | --- |
| UART | VA = PA，1 页 | R/W |
| CLINT | 不映射，由 OpenSBI 管理 | — |
| PLIC | VA = PA，完整 MMIO 区 | R/W |
| 内核代码 | `KERNEL_BASE` 至 `KERNEL_DATA` | R/X |
| 内核数据与动态 RAM | `KERNEL_DATA` 至 `PHYS_MEM_END` | R/W |

## 4. 初次实验记录与复现方法

生产内核验收命令：

```bash
make clean && make build
riscv64-linux-gnu-readelf -h target/kernel/kernel-qemu.elf
make run
```

| 检查 | 实际结果 |
| --- | --- |
| `-Wall -Werror` 干净构建 | 通过 |
| ELF 入口 | `0x80200000` |
| OpenSBI 双 hart 启动 | CPU 0 和 CPU 1 均输出启动信息 |
| GDB 断点 | 命中 `main`，`pc=0x80200020` |

临时专项内核在正式页表占用内核页之前，让两个 hart 并发分配和释放全部
1024 个内核页，并覆盖用户页、跨页映射和权限矩阵。关键输出为：

```text
SELFTEST pmem-kernel parallel/full/zero: PASS
SELFTEST pmem-user range/free/zero: PASS
SELFTEST Sv39 map/remap/unmap/boundaries: PASS
SELFTEST kernel permission matrix: PASS
SELFTEST ALL LAB2 TESTS: PASS
cpu 1 is booting with OpenSBI!
cpu 0 is booting with OpenSBI!
```

专项测试还覆盖了 `PGSIZE+1` 跨 2 MiB 边界、`VA_MAX-PGSIZE`、同 VA 重映射以及
CLINT 未映射。课程测试会建立 W-only PTE；这只用于检查页表结构，因为 RISC-V
[特权规范](https://docs.riscv.org/reference/isa/v20250508/_attachments/riscv-privileged.pdf#page=141)将 R=0、W=1 视为保留编码。临时表只做位模式打印，从未装入 satp。实际内核页表拒绝该组合，也检查物理地址起点和末页均在 56 位范围内。课件中两个 VA 引用同一物理页，验证时等最后一个别名解除再释放，以免留下悬空映射。

## 5. 理解、衔接与当前边界

Lab1 解决了“内核如何启动并安全打印”，Lab2 则使用其自旋锁保护物理页池，并将内核
从直接物理地址访问推进到 Sv39 虚拟地址翻译。内核目前仍使用 VA=PA 的等值映射，
但已建立了后续用户页表、进程隔离和内存保护所需的基础。

中断与时钟从 Lab3 开始实现，VisionFive 2 的双平台入口从 Lab5 引入。本分支保留 Lab2 课程接口。

## 6. 结论

Lab2 必做任务已完成：物理页分配器能够在双 hart 下保持一致，Sv39 页表能正确
建立和撤销映射，内核能在 OpenSBI 环境下启用分页并继续双 hart 运行。更完整的
设计和验证细节见 [`docs/lab2.md`](docs/lab2.md)。
