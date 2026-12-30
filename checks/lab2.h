/* Included only in the test copy of pmem.c, so no allocator internals are exported. */
static uint64 pages[KERN_PAGES];
static unsigned arrived[3];

static void rendezvous(int n)
{
    __atomic_add_fetch(&arrived[n], 1, __ATOMIC_SEQ_CST);
    while (__atomic_load_n(&arrived[n], __ATOMIC_SEQ_CST) != 2)
        ;
}

static void free_empty_tree(pgtbl_t pt, int level)
{
    for (int i = 0; i < 512; i++) {
        if (!(pt[i] & PTE_V)) continue;
        assert(level && PTE_CHECK(pt[i]), "scratch table still has leaves");
        free_empty_tree((pgtbl_t)PTE_TO_PA(pt[i]), level - 1);
    }
    pmem_free((uint64)pt, true);
}

void parallel_pages(void)
{
    int id = r_tp();
    rendezvous(0);
    for (int i = id; i < KERN_PAGES; i += 2) {
        uint64 p = (uint64)pmem_alloc(true);
        assert(p >= kern_region.begin && p < kern_region.end && p % PGSIZE == 0, "kernel range");
        pages[i] = p;
        *(uint64 *)p = i + 1;
    }
    rendezvous(1);
    assert(kern_region.allocable == 0, "not exhausted");
    for (int i = id; i < KERN_PAGES; i += 2)
        assert(*(uint64 *)pages[i] == i + 1, "page alias");
    rendezvous(2);
    for (int i = id; i < KERN_PAGES; i += 2)
        pmem_free(pages[i], true);
    static unsigned done;
    if (__atomic_add_fetch(&done, 1, __ATOMIC_SEQ_CST) != 2)
        return;
    assert(kern_region.allocable == KERN_PAGES, "kernel leak");
    printf("KERNEL_POOL restored=%d\n", kern_region.allocable);

    unsigned initial = user_region.allocable;
    for (int i = 0; i < 10; i++) {
        uint64 p = (uint64)pmem_alloc(false);
        assert(p >= user_region.begin && p < user_region.end && p % PGSIZE == 0, "user range");
        pages[i] = p;
        memset((void *)p, 0xaa, PGSIZE);
    }
    assert(user_region.allocable == initial - 10, "user count");
    for (int i = 0; i < 10; i++)
        pmem_free(pages[i], false);
    assert(user_region.allocable == initial, "user leak");
    for (int i = 0; i < 10; i++) {
        uint64 *p = pmem_alloc(false);
        pages[i] = (uint64)p;
        for (int j = 0; j < PGSIZE / sizeof(*p); j++)
            assert(p[j] == 0, "zero fill");
    }
    for (int i = 0; i < 10; i++)
        pmem_free(pages[i], false);
    assert(user_region.allocable == initial, "reallocation leak");
    printf("test_case_2 passed!\n");

    pgtbl_t pt = pmem_alloc(true);
    uint64 va = (1UL << 21) - PGSIZE;
    uint64 p0 = (uint64)pmem_alloc(false), p1 = (uint64)pmem_alloc(false);
    uint64 pa = p0 < p1 ? p0 : p1;
    assert(pa + PGSIZE == (p0 < p1 ? p1 : p0), "test pages not adjacent");
    assert(vm_getpte(pt, va, false) == NULL, "empty root");
    vm_mappages(pt, va, pa, PGSIZE + 1, PTE_R | PTE_W);
    for (int i = 0; i < 2; i++) {
        pte_t pte = *vm_getpte(pt, va + i * PGSIZE, false);
        assert(PTE_TO_PA(pte) == pa + i * PGSIZE, "address");
        assert(PTE_FLAGS(pte) == (PTE_V | PTE_R | PTE_W), "rw flags");
    }
    vm_mappages(pt, va, pa, PGSIZE, PTE_R);
    assert(PTE_FLAGS(*vm_getpte(pt, va, false)) == (PTE_V | PTE_R), "read only");
    vm_unmappages(pt, va, PGSIZE + 1, false);
    for (int i = 0; i < 2; i++)
        assert(!(*vm_getpte(pt, va + i * PGSIZE, false) & PTE_V), "stale PTE");
    pmem_free(pa + PGSIZE, false);
    vm_mappages(pt, VA_MAX - PGSIZE, pa, PGSIZE, PTE_R);
    vm_unmappages(pt, VA_MAX - PGSIZE, PGSIZE, true);
    assert(user_region.allocable == initial, "unmap ownership");
    /* The course prints raw permission bits on a scratch tree, never loaded into satp. */
    uint64 mem[5];
    for (int i = 0; i < 5; i++) mem[i] = (uint64)pmem_alloc(false);
    vm_mappages(pt, 0, mem[0], PGSIZE, PTE_R);
    vm_mappages(pt, PGSIZE * 10, mem[1], PGSIZE / 2, PTE_R | PTE_W);
    vm_mappages(pt, PGSIZE * 512, mem[2], PGSIZE - 1, PTE_R | PTE_X);
    vm_mappages(pt, PGSIZE * 512 * 512, mem[2], PGSIZE, PTE_R | PTE_X);
    vm_mappages(pt, VA_MAX - PGSIZE, mem[4], PGSIZE, PTE_W);
    vm_print(pt);
    vm_mappages(pt, 0, mem[0], PGSIZE, PTE_W);
    vm_unmappages(pt, PGSIZE * 10, PGSIZE, true);
    vm_unmappages(pt, PGSIZE * 512, PGSIZE, false);
    vm_print(pt);
    assert(PTE_FLAGS(*vm_getpte(pt, 0, false)) == (PTE_V | PTE_W), "raw remap");
    assert(PTE_FLAGS(*vm_getpte(pt, VA_MAX - PGSIZE, false)) == (PTE_V | PTE_W), "raw last VA");
    assert(PTE_TO_PA(*vm_getpte(pt, PGSIZE * 512 * 512, false)) == mem[2], "alias");
    vm_unmappages(pt, 0, PGSIZE, true);
    vm_unmappages(pt, PGSIZE * 512 * 512, PGSIZE, true);
    vm_unmappages(pt, VA_MAX - PGSIZE, PGSIZE, true);
    pmem_free(mem[3], false);
    free_empty_tree(pt, 2);
    assert(user_region.allocable == initial && kern_region.allocable == KERN_PAGES, "tree leak");
    printf("LAB2_STRUCTURE_PASS\n");
    printf("test_mapping_and_unmapping passed!\n");
}
