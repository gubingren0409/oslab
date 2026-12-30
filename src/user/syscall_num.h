#define SYS_brk 1               // 调整堆边界
#define SYS_mmap 2              // 创建内存映射
#define SYS_munmap 3            // 解除内存映射
#define SYS_fork 4              // 进程复制
#define SYS_wait 5              // 等待子进程退出
#define SYS_exit 6              // 进程退出
#define SYS_sleep 7             // 进程睡眠一段时间
#define SYS_getpid 8            // 获取当前进程的ID
#define SYS_exec 9              // 执行ELF文件
#define SYS_open 10             // 打开文件
#define SYS_close 11            // 关闭文件
#define SYS_read 12             // 读取文件
#define SYS_write 13            // 写入文件
#define SYS_lseek 14            // 移动读写指针
#define SYS_dup 15              // 复制文件权限
#define SYS_fstat 16            // 获取文件状态信息
#define SYS_get_dentries 17     // 获取目录下所有有效目录项
#define SYS_mkdir 18            // 创建目录文件
#define SYS_chdir 19            // 切换工作目录
#define SYS_print_cwd 20        // 打印工作目录的绝对路径
#define SYS_link 21             // 建立硬链接
#define SYS_unlink 22           // 解除硬链接

#ifdef OSLAB_PLUS
#define SYS_vmstat 23
#define SYS_ps 24
#define SYS_pipe 25
#define SYS_dup2 26
#define SYS_getcwd 27
#define SYS_mapfile 28
#define SYS_filecrc 29
#define CRC_MAX_FILES 4
#define MAP_FILE_RO 0
#define MAP_FILE_PRIVATE 1
#define VM_FREE_USER 0
#define VM_FREE_KERNEL 1
#define VM_LARGEST_KERNEL (~1UL)  // outside Sv39, keep address 2 invalid
#define VM_REFS 0xff
#define VM_COW 0x100
#define VM_WRITE 0x200
#endif

#ifdef OSLAB_LEGACY_TEST
#define SYS_print_str 61
#define SYS_print_int 62
#endif
