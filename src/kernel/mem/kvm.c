#include "mod.h"

// 内核页表
static pgtbl_t kernel_pgtbl;

// 根据pagetable,找到va对应的pte
// 若设置alloc=true 则在PTE无效时尝试申请一个物理页
// 成功返回PTE, 失败返回NULL
// 提示：使用 VA_TO_VPN + PTE_TO_PA + PA_TO_PTE
static pte_t *walk_to(pgtbl_t pgtbl, uint64 va, bool alloc, int stop)
{
    assert(pgtbl != NULL, "vm_getpte: null pagetable");
    assert(((uint64)pgtbl % PGSIZE) == 0, "vm_getpte: unaligned pagetable");
    assert(va < VA_MAX, "vm_getpte: va out of range");

    for (int level = 2; level > stop; level--)
    {
        pte_t *pte = &pgtbl[VA_TO_VPN(va, level)];

        if (*pte & PTE_V)
        {
#ifdef LAB2_BUDDY
            if (level == 1 && !PTE_CHECK(*pte))
                return NULL;  // A 2 MiB leaf has no level-0 PTE.
#endif
            assert(PTE_CHECK(*pte), "vm_getpte: unexpected large page");
            pgtbl = (pgtbl_t)PTE_TO_PA(*pte);
            assert(((uint64)pgtbl % PGSIZE) == 0,
                   "vm_getpte: unaligned child pagetable");
            continue;
        }

        if (!alloc)
            return NULL;

        pgtbl = (pgtbl_t)pmem_alloc(true);
        assert(pgtbl != NULL, "vm_getpte: cannot allocate pagetable");
        assert(((uint64)pgtbl % PGSIZE) == 0,
               "vm_getpte: allocated unaligned pagetable");
        memset(pgtbl, 0, PGSIZE);
        *pte = PA_TO_PTE(pgtbl) | PTE_V;
    }

    return &pgtbl[VA_TO_VPN(va, stop)];
}

pte_t *vm_getpte(pgtbl_t pgtbl, uint64 va, bool alloc)
{
    return walk_to(pgtbl, va, alloc, 0);
}

#ifdef LAB2_BUDDY
#define LARGE_SIZE (512UL * PGSIZE)

bool vm_map_2m(pgtbl_t root, uint64 va, uint64 pa)
{
    if (va % LARGE_SIZE || pa % LARGE_SIZE || va >= VA_MAX || pa >= (1UL << 56))
        return false;
    pte_t *pte = walk_to(root, va, true, 1);
    if (*pte & PTE_V)
        return false;
    *pte = PA_TO_PTE(pa) | PTE_V | PTE_R | PTE_W;
    sfence_vma();
    return true;
}

bool vm_split_2m(pgtbl_t root, uint64 va)
{
    if (va % LARGE_SIZE || va >= VA_MAX)
        return false;
    pte_t *pte = walk_to(root, va, false, 1);
    if (!pte || !(*pte & PTE_V) || PTE_CHECK(*pte))
        return false;
    uint64 pa = PTE_TO_PA(*pte);
    pgtbl_t child = pmem_alloc(true);
    for (int i = 0; i < 512; i++)
        child[i] = PA_TO_PTE(pa + i * PGSIZE) | PTE_FLAGS(*pte);
    // Invalidate the old leaf before publishing a non-leaf at the same VPN.
    *pte = 0;
    sfence_vma();
    *pte = PA_TO_PTE(child) | PTE_V;
    sfence_vma();
    return true;
}
#endif

// 在pgtbl中建立 [va, va + len) -> [pa, pa + len) 的映射
// 本质是找到va在页表对应位置的pte并修改它
// 检查: va pa 应当是 page-aligned, len(字节数) > 0, va + len <= VA_MAX
// 注意: perm 应该如何使用
void vm_mappages(pgtbl_t pgtbl, uint64 va, uint64 pa, uint64 len, int perm)
{
    const int allowed_perm = PTE_R | PTE_W | PTE_X | PTE_U |
                             PTE_G | PTE_A | PTE_D;

    assert(pgtbl != NULL, "vm_mappages: null pagetable");
    assert(((uint64)pgtbl % PGSIZE) == 0,
           "vm_mappages: unaligned pagetable");
    assert((va % PGSIZE) == 0, "vm_mappages: va not page-aligned");
    assert((pa % PGSIZE) == 0, "vm_mappages: pa not page-aligned");
    assert(len > 0, "vm_mappages: zero length");
    assert(va < VA_MAX && len <= VA_MAX - va,
           "vm_mappages: va range out of bounds");
    assert((perm & ~allowed_perm) == 0,
           "vm_mappages: invalid permission bits");
    assert((perm & (PTE_R | PTE_W | PTE_X)) != 0,
           "vm_mappages: leaf has no permission");

    // Lab2 的结构实验在未启用的表上打印 W-only 原始位。
    // 本阶段唯一写入 satp 的表是 kernel_pgtbl，禁止向它写入该保留编码。
    assert(pgtbl != kernel_pgtbl || !(perm & PTE_W) || (perm & PTE_R),
           "vm_mappages: write requires read");
    uint64 last = va + ((len - 1) / PGSIZE) * PGSIZE;
    uint64 span = last - va;
    assert(pa < (1ul << 56) && span < (1ul << 56) - pa,
           "vm_mappages: pa out of Sv39 range");

    for (;;)
    {
        pte_t *pte = vm_getpte(pgtbl, va, true);
        assert(pte != NULL, "vm_mappages: pte allocation failed");
        assert(!((*pte & PTE_V) && PTE_CHECK(*pte)),
               "vm_mappages: invalid level-0 pagetable");

        // Re-mapping an existing leaf is intentional: callers may replace
        // its physical page or permissions without first unmapping it.
        *pte = PA_TO_PTE(pa) | (uint64)perm | PTE_V;

        if (va == last)
            break;
        va += PGSIZE;
        pa += PGSIZE;
    }
}

// 解除pgtbl中[va, va+len)区域的映射
// 如果freeit == true则释放对应物理页, 默认是用户的物理页
void vm_unmappages(pgtbl_t pgtbl, uint64 va, uint64 len, bool freeit)
{
    assert(pgtbl != NULL, "vm_unmappages: null pagetable");
    assert(((uint64)pgtbl % PGSIZE) == 0,
           "vm_unmappages: unaligned pagetable");
    assert((va % PGSIZE) == 0, "vm_unmappages: va not page-aligned");
    assert(len > 0, "vm_unmappages: zero length");
    assert(va < VA_MAX && len <= VA_MAX - va,
           "vm_unmappages: va range out of bounds");

    uint64 last = va + ((len - 1) / PGSIZE) * PGSIZE;

    for (;;)
    {
        pte_t *pte = vm_getpte(pgtbl, va, false);
        assert(pte != NULL, "vm_unmappages: pte not found");
        assert((*pte & PTE_V) != 0, "vm_unmappages: page not mapped");
        assert(!PTE_CHECK(*pte), "vm_unmappages: non-leaf pte");

        uint64 pa = PTE_TO_PA(*pte);
        *pte = 0;
        if (freeit)
            pmem_free(pa, false);

        if (va == last)
            break;
        va += PGSIZE;
    }
}

// 完成UART、PLIC、内核代码区、内核数据区、可分配区域的页表映射
// CLINT属于M-mode资源，OpenSBI版内核通过SBI管理timer/IPI，不直接映射。
// 相当于部分填充kernel_pgtbl
void kvm_init()
{
    assert(kernel_pgtbl == NULL, "kvm_init: already initialized");

    kernel_pgtbl = (pgtbl_t)pmem_alloc(true);
    assert(kernel_pgtbl != NULL, "kvm_init: cannot allocate pagetable");
    assert(((uint64)kernel_pgtbl % PGSIZE) == 0,
           "kvm_init: unaligned pagetable");
    memset(kernel_pgtbl, 0, PGSIZE);

    // Device registers are mapped read-write at their physical addresses.
    vm_mappages(kernel_pgtbl, UART_BASE, UART_BASE, PGSIZE,
                PTE_R | PTE_W);
    vm_mappages(kernel_pgtbl, PLIC_BASE, PLIC_BASE, PLIC_SIZE,
                PTE_R | PTE_W);

    // OpenSBI occupies the RAM below KERNEL_BASE and remains unmapped.
    vm_mappages(kernel_pgtbl, KERNEL_BASE, KERNEL_BASE,
                (uint64)KERNEL_DATA - KERNEL_BASE, PTE_R | PTE_X);
    vm_mappages(kernel_pgtbl, (uint64)KERNEL_DATA, (uint64)KERNEL_DATA,
                PHYS_MEM_END - (uint64)KERNEL_DATA, PTE_R | PTE_W);
}

// 每个CPU都需要调用, 从不使用页表切换到使用内核页表
// 切换后需要刷新TLB里面的缓存
void kvm_inithart()
{
    w_satp(MAKE_SATP(kernel_pgtbl));
    sfence_vma();
}

// 输出页表内容(for debug)
void vm_print(pgtbl_t pgtbl)
{
    // 顶级页表，次级页表，低级页表
    pgtbl_t pgtbl_2 = pgtbl, pgtbl_1 = NULL, pgtbl_0 = NULL;
    pte_t pte;

    printf("level-2 pgtbl: pa = %p\n", pgtbl_2);
    for (int i = 0; i < PGSIZE / sizeof(pte_t); i++)
    {
        pte = pgtbl_2[i];
        if (!((pte)&PTE_V))
            continue;
        assert(PTE_CHECK(pte), "vm_print: pte check fail (1)");
        pgtbl_1 = (pgtbl_t)PTE_TO_PA(pte);
        printf(".. level-1 pgtbl %d: pa = %p\n", i, pgtbl_1);

        for (int j = 0; j < PGSIZE / sizeof(pte_t); j++)
        {
            pte = pgtbl_1[j];
            if (!((pte)&PTE_V))
                continue;
#ifdef LAB2_BUDDY
            if (!PTE_CHECK(pte)) {
                printf(".. .. 2 MiB leaf %d: pa = %p\n", j, PTE_TO_PA(pte));
                continue;
            }
#endif
            assert(PTE_CHECK(pte), "vm_print: pte check fail (2)");
            pgtbl_0 = (pgtbl_t)PTE_TO_PA(pte);
            printf(".. .. level-0 pgtbl %d: pa = %p\n", j, pgtbl_0);

            for (int k = 0; k < PGSIZE / sizeof(pte_t); k++)
            {
                pte = pgtbl_0[k];
                if (!((pte)&PTE_V))
                    continue;
                assert(!PTE_CHECK(pte), "vm_print: pte check fail (3)");
                printf(".. .. .. physical page %d: pa = %p flags = %d\n", k, (uint64)PTE_TO_PA(pte), (int)PTE_FLAGS(pte));
            }
        }
    }
}
