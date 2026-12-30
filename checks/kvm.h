/* Call after kvm_init, before the first hart installs this table. */
void check_kernel_map(void)
{
    uint64 va[] = {UART_BASE, PLIC_BASE, PLIC_BASE + PLIC_SIZE - PGSIZE,
                   KERNEL_BASE, (uint64)KERNEL_DATA - PGSIZE, (uint64)KERNEL_DATA,
                   (uint64)ALLOC_BEGIN, PHYS_MEM_END - PGSIZE};
    for (int i = 0; i < sizeof(va)/sizeof(*va); i++) {
        pte_t *pte = vm_getpte(kernel_pgtbl, va[i], false);
        int perm = (va[i] >= KERNEL_BASE && va[i] < (uint64)KERNEL_DATA) ? PTE_X : PTE_W;
        assert(pte && PTE_TO_PA(*pte) == va[i], "kvm: identity map");
        assert(PTE_FLAGS(*pte) == (PTE_V|PTE_R|perm), "kvm: leaf permissions");
    }
    uint64 holes[] = {0, 0x02000000, PHYS_MEM_BASE, KERNEL_BASE - PGSIZE, PHYS_MEM_END};
    for (int i = 0; i < sizeof(holes)/sizeof(*holes); i++) {
        pte_t *pte = vm_getpte(kernel_pgtbl, holes[i], false);
        assert(!pte || !(*pte & PTE_V), "kvm: reserved range");
    }
    printf("KVM_MAP_PASS identity=8 absent=5\n");
}
