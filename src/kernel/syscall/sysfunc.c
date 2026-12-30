#include "mod.h"

uint64 sys_brk(void)
{
    proc_t *p = myproc();
    uint64 next = arg_raw(0), old = p->heap_top;
    if (next == 0)
        return old;
    if (next < p->heap_base || next > MMAP_BEGIN)
        return -1;
    uint64 diff = next > old ? next - old : old - next;
    if (diff > 0xfffffffful)
        return -1;
    uint64 result = next >= old ? uvm_heap_grow(p->pgtbl, old, diff, PTE_R | PTE_W) :
                                 uvm_heap_ungrow(p->pgtbl, old, diff);
    if (result == 0)
        return -1;
    p->heap_top = result;
    return result;
}

uint64 sys_mmap(void)
{
    uint64 begin = arg_raw(0), len = arg_raw(1);
    if (len == 0 || len > 0xfffffffful || len % PGSIZE || begin % PGSIZE)
        return 0;
    return uvm_mmap(begin, len / PGSIZE, PTE_R | PTE_W | PTE_U);
}

uint64 sys_munmap(void)
{
    uint64 begin = arg_raw(0), len = arg_raw(1);
    if (len == 0 || len > 0xfffffffful || len % PGSIZE || begin % PGSIZE)
        return -1;
    return uvm_munmap(begin, len / PGSIZE);
}


#ifdef OSLAB_PLUS
uint64 sys_ps(void)
{
    uint64 cursor = arg_raw(0);
    if (cursor > N_PROC && cursor != (uint64)-1)
        return -1;
    if (cursor != N_PROC && !user_range(arg_raw(1), sizeof(struct proc_info), PTE_W))
        return -1;
    return proc_snapshot((int)cursor, arg_raw(1));
}

// Scalar result: inspecting a page must not itself write to a COW buffer.
// Never expose a physical address or any other process's mappings.
uint64 sys_vmstat(void)
{
    uint64 va = arg_raw(0);
    if (va == VM_FREE_USER || va == VM_FREE_KERNEL)
        return pmem_available(va == VM_FREE_KERNEL);
    if (va == VM_LARGEST_KERNEL)
        return pmem_largest();
    if (va < USER_BASE || va >= TRAPFRAME)
        return -1;
    pte_t *pte = vm_getpte(myproc()->pgtbl, va, false);
    if (!pte || PTE_CHECK(*pte) || (*pte & (PTE_V | PTE_U)) != (PTE_V | PTE_U))
        return -1;
    unsigned flags = (*pte & PTE_W) ? VM_WRITE : 0;
#ifdef OSLAB_COW
    if (*pte & PTE_COW)
        flags |= VM_COW;
    return flags | pmem_refs(PTE_TO_PA(*pte));
#else
    return flags | 1;
#endif
}
#endif

uint64 sys_print_str(void)
{
    char buf[STR_MAXLEN];
    if (arg_str(0, buf, sizeof(buf)) < 0)
        return -1;
    printf("%s", buf);
    return 0;
}

uint64 sys_print_int(void)
{
    printf("%d", (int)arg_raw(0));
    return 0;
}

uint64 sys_getpid(void)
{
    return myproc()->pid;
}

uint64 sys_fork(void)
{
    return proc_fork();
}

uint64 sys_wait(void)
{
#ifdef OSLAB_PLUS
    if (arg_raw(0) && !user_range(arg_raw(0), sizeof(int), PTE_W))
        return -1;
#endif
    return proc_wait(arg_raw(0));
}

uint64 sys_exit(void)
{
    proc_exit((int)arg_raw(0));
}

uint64 sys_sleep(void)
{
    timer_wait(arg_raw(0));
    return 0;
}
