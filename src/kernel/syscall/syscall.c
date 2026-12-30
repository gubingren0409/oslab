#include "mod.h"
#ifdef OSLAB_SELFTEST
extern uint64 memory_sleeplock_test(void);
#endif

static uint64 (*const syscalls[])(void) = {
    [SYS_brk] = sys_brk,
    [SYS_mmap] = sys_mmap,
    [SYS_munmap] = sys_munmap,
    [SYS_fork] = sys_fork,
    [SYS_wait] = sys_wait,
    [SYS_exit] = sys_exit,
    [SYS_sleep] = sys_sleep,
    [SYS_getpid] = sys_getpid,
    [SYS_exec] = sys_exec,
    [SYS_open] = sys_open,
    [SYS_close] = sys_close,
    [SYS_read] = sys_read,
    [SYS_write] = sys_write,
    [SYS_lseek] = sys_lseek,
    [SYS_dup] = sys_dup,
    [SYS_fstat] = sys_fstat,
    [SYS_get_dentries] = sys_get_dentries,
    [SYS_mkdir] = sys_mkdir,
    [SYS_chdir] = sys_chdir,
    [SYS_print_cwd] = sys_print_cwd,
    [SYS_link] = sys_link,
    [SYS_unlink] = sys_unlink,
#ifdef OSLAB_PLUS
    [SYS_vmstat] = sys_vmstat,
    [SYS_ps] = sys_ps,
    [SYS_pipe] = sys_pipe,
    [SYS_dup2] = sys_dup2,
    [SYS_getcwd] = sys_getcwd,
    [SYS_mapfile] = sys_mapfile,
    [SYS_filecrc] = sys_filecrc,
#endif
#ifdef OSLAB_LEGACY_TEST
    [SYS_print_str] = sys_print_str,
    [SYS_print_int] = sys_print_int,
#endif
#ifdef OSLAB_SELFTEST
    [63] = memory_sleeplock_test,
#endif
};

void syscall(void)
{
    proc_t *p = myproc();
    assert(p && p->tf, "syscall: no process");
    uint64 n = p->tf->a7;
    uint64 result = n < sizeof(syscalls) / sizeof(syscalls[0]) && syscalls[n] ?
                syscalls[n]() : (uint64)-1;
    myproc()->tf->a0 = result;
}

uint64 arg_raw(int n)
{
    proc_t *p = myproc();
    assert(p && p->tf && n >= 0 && n < 6, "arg_raw: invalid context/index");
    return (&p->tf->a0)[n];
}

void arg_uint32(int n, uint32 *value)
{
    assert(value != NULL, "arg_uint32: null output");
    *value = arg_raw(n);
}

void arg_uint64(int n, uint64 *value)
{
    assert(value != NULL, "arg_uint64: null output");
    *value = arg_raw(n);
}

int user_string(uint64 addr, char *buf, int maxlen)
{
    // Stop at the first NUL. A pathname at page end need not map its successor.
    while (maxlen > 0) {
        int n = MIN(maxlen, PGSIZE - addr % PGSIZE);
        if (!user_range(addr, n, PTE_R))
            return -1;
        if (!uvm_copyin_str(myproc()->pgtbl, (uint64)buf, addr, n))
            return 0;
        addr += n;
        buf += n;
        maxlen -= n;
    }
    return -1;
}

int arg_str(int n, char *buf, int maxlen)
{
    return user_string(arg_raw(n), buf, maxlen);
}
