#include "src/kernel/mem/buddy.h"

/* Only the boot hart is active here. Remove the temporary alias before hart_start. */
void large_page_test(void)
{
    pgtbl_t root = (pgtbl_t)((r_satp() & ((1ULL << 44) - 1)) << 12);
    const uint64 va = 1UL << 30, mid = va + BUDDY_SIZE/2;
    volatile uint8 *buf = buddy_alloc(BUDDY_MAX);
    volatile uint8 *alias = (volatile uint8 *)va;
    uint64 pa = (uint64)buf;
    assert(buf && !root[1], "large: reserved slot");
    assert(!vm_map_2m(root, va+PGSIZE, pa) && !vm_map_2m(root, va, pa+PGSIZE),
           "large: reject misalignment");
    assert(vm_map_2m(root, va, pa) && !vm_map_2m(root, va, pa), "large: map once");
    pgtbl_t level1 = (pgtbl_t)PTE_TO_PA(root[1]);
    assert(!PTE_CHECK(level1[0]) && PTE_TO_PA(level1[0]) == pa, "large: leaf");
    assert(!vm_getpte(root, mid, false), "large: do not descend into data");

    for (int i = 0; i < BUDDY_PAGES; i++) {
        uint32 off = i * PGSIZE;
        alias[off] = (uint8)(i + 1);
        buf[off+PGSIZE-1] = (uint8)(i + 3);
    }
    assert(vm_split_2m(root, va) && !vm_split_2m(root, va), "large: split once");
    assert(PTE_CHECK(level1[0]), "large: expected child table");
    pgtbl_t level0 = (pgtbl_t)PTE_TO_PA(level1[0]);
    for (int i = 0; i < BUDDY_PAGES; i++) {
        uint32 off = i * PGSIZE;
        assert(PTE_TO_PA(level0[i]) == pa+off && (level0[i] & (PTE_V|PTE_R|PTE_W|PTE_X)) == (PTE_V|PTE_R|PTE_W),
               "large: split PTE");
        assert(buf[off] == (uint8)(i + 1) && alias[off+PGSIZE-1] == (uint8)(i + 3),
               "large: alias");
    }

    // The buddy allocator still owns the entire region, so never free 4 KiB parts.
    vm_unmappages(root, mid, PGSIZE, false);
    sfence_vma();
    assert(!*vm_getpte(root, mid, false), "large: hole");
    assert(alias[mid-va-1] == (uint8)(255+3) &&
           alias[mid-va+PGSIZE] == (uint8)(257+1), "large: adjacent pages");

    // Access both sides of the replacement, not just the PTE in memory.
    vm_mappages(root, mid, pa + BUDDY_SIZE/2 + PGSIZE, PGSIZE, PTE_R | PTE_W);
    sfence_vma();
    alias[mid-va] = 0x55;
    assert(alias[mid-va+PGSIZE] == 0x55 && buf[mid-va] == 1, "large: stale translation");
    vm_unmappages(root, mid, PGSIZE, false);
    root[1] = 0;
    sfence_vma();
    pmem_free((uint64)level0, true);
    pmem_free((uint64)level1, true);
    assert(buddy_free((void *)buf, BUDDY_MAX), "large: release");
    printf("LARGE_PAGE_PASS bytes=2097152 lower_tables=1->2 leaves=512 hole=256 remapped=257\n");
}
