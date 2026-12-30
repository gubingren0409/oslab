#pragma once
#include "../arch/type.h"
#include "../lock/type.h"
#ifdef OSLAB_PLUS
#include "procinfo.h"
#endif
#define N_PROC 32
#define N_OPEN_FILE_PER_PROC 10

enum proc_state { UNUSED, EMBRYO, SLEEPING, RUNNABLE, RUNNING, ZOMBIE };

// 同优先级的上下文
typedef struct context
{
    uint64 ra; // 返回地址
    uint64 sp; // 栈指针

    // callee-saved通用寄存器
    uint64 s0;
    uint64 s1;
    uint64 s2;
    uint64 s3;
    uint64 s4;
    uint64 s5;
    uint64 s6;
    uint64 s7;
    uint64 s8;
    uint64 s9;
    uint64 s10;
    uint64 s11;
} context_t;

// 跨优先级的上下文
typedef struct trapframe
{
    /*   0 */ uint64 user_to_kern_satp;        // kernel page table
    /*   8 */ uint64 user_to_kern_sp;          // top of process's kernel stack
    /*  16 */ uint64 user_to_kern_trapvector;  // usertrap()
    /*  24 */ uint64 user_to_kern_epc;         // saved user program counter
    /*  32 */ uint64 user_to_kern_hartid;      // saved kernel tp

    // 全部通用寄存器
    /*  40 */ uint64 ra;
    /*  48 */ uint64 sp;
    /*  56 */ uint64 gp;
    /*  64 */ uint64 tp;
    /*  72 */ uint64 t0;
    /*  80 */ uint64 t1;
    /*  88 */ uint64 t2;
    /*  96 */ uint64 s0;
    /* 104 */ uint64 s1;
    /* 112 */ uint64 a0;
    /* 120 */ uint64 a1;
    /* 128 */ uint64 a2;
    /* 136 */ uint64 a3;
    /* 144 */ uint64 a4;
    /* 152 */ uint64 a5;
    /* 160 */ uint64 a6;
    /* 168 */ uint64 a7;
    /* 176 */ uint64 s2;
    /* 184 */ uint64 s3;
    /* 192 */ uint64 s4;
    /* 200 */ uint64 s5;
    /* 208 */ uint64 s6;
    /* 216 */ uint64 s7;
    /* 224 */ uint64 s8;
    /* 232 */ uint64 s9;
    /* 240 */ uint64 s10;
    /* 248 */ uint64 s11;
    /* 256 */ uint64 t3;
    /* 264 */ uint64 t4;
    /* 272 */ uint64 t5;
    /* 280 */ uint64 t6;
} trapframe_t;

_Static_assert(sizeof(trapframe_t) == 288, "trapframe ABI size");
_Static_assert(__builtin_offsetof(trapframe_t, a0) == 112,
               "trapframe ABI a0 offset");
_Static_assert(__builtin_offsetof(trapframe_t, t6) == 280,
               "trapframe ABI t6 offset");

// 外部结构体
typedef uint64 *pgtbl_t;

// 进程
typedef struct proc
{
    int pid; // 标识符
    char name[16];
    spinlock_t lk;
    enum proc_state state;
#ifdef OSLAB_PLUS
    struct sched_info sched;
    void (*kentry)(void *);
    void *karg;
#endif
#ifdef OSLAB_MLFQ
    struct proc *ready_next;
    uint64 ready_at;
#endif
    struct proc *parent;
    int exit_code;
    void *sleep_space;

    pgtbl_t pgtbl;       // 用户态页表
    uint64 heap_top;     // 用户堆顶(以字节为单位)
    uint64 heap_base;
    struct inode *cwd;
    struct file *open_file[N_OPEN_FILE_PER_PROC];
    uint64 ustack_npage; // 用户栈占用的页面数量
    struct mmap_region *mmap;
    trapframe_t *tf;     // 用户态内核态切换时的运行环境暂存空间

    uint64 kstack;       // 内核栈的虚拟地址
    context_t ctx;       // 内核态进程上下文
} proc_t;
