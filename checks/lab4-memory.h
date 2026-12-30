/* Run before kvm_init in a disposable pmem.c. Leave all 1024 pages available. */
void test_rollback(void)
{
    const uint64 edge = 1UL << 21;
    const uint64 last = edge - PGSIZE;
    static void *held[KERN_PAGES];
    pgtbl_t pt = pmem_alloc(true);
    assert(vm_mappages(pt, 0, 0, PGSIZE, PTE_W) == -1, "W-only");
    assert(vm_mappages(pt, 0, 1UL << 56, PGSIZE, PTE_R) == -1, "bad physical address");

    /* The first page needs two new tables. The next one crosses a 2 MiB boundary. */
    int count = 0;
    while (kern_region.allocable > 1)
        held[count++] = pmem_alloc(true);
    assert(vm_getpte(pt, last, true) == NULL, "expected second-level OOM");
    assert(pt[0] == 0 && kern_region.allocable == 1, "leaked first table");
    pmem_free((uint64)held[--count], true);
    assert(vm_mappages(pt, last, 0, 2 * PGSIZE, PTE_R) == -1, "expected crossing OOM");
    assert(pt[0] == 0 && kern_region.allocable == 2, "partially published mapping");

    /* A software-only leaf must not be mistaken for a newly available slot. */
    pte_t *leaf = vm_getpte(pt, edge, true);
    assert(leaf && kern_region.allocable == 0, "table count");
    *leaf = 1UL << 9;
    assert(vm_mappages(pt, last, 0, 2 * PGSIZE, PTE_R) == -1, "software entry");
    assert(*leaf == (1UL << 9) && !vm_getpte(pt, last, false), "software entry lost");
    *leaf = 0;
    assert(!vm_mappages(pt, edge, PGSIZE, PGSIZE, PTE_R), "reuse existing table");
    pte_t old = *leaf;
    assert(vm_mappages(pt, edge, 0, PGSIZE, PTE_X) == -1 && *leaf == old, "duplicate");
    vm_unmappages(pt, edge, PGSIZE, false);
    vm_freewalk(pt);
    while (count)
        pmem_free((uint64)held[--count], true);
    assert(kern_region.allocable == KERN_PAGES, "pool not restored");
    printf("LAB4_ROLLBACK_PASS pool=%d\n", kern_region.allocable);
}
