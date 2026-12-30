#ifdef OSLAB_PLUS
#include "mod.h"
#include "../fs/mod.h"

// Private file mappings reserve VA only. The descriptor's current offset never
// participates. A region keeps the inode alive after close and unlink.
uint64 uvm_mapfile(inode_t *ip, uint64 offset, uint64 bytes, bool writable)
{
    if (offset % PGSIZE || !bytes || bytes > MMAP_END - MMAP_BEGIN)
        return 0;
    inode_lock(ip);
    uint32 size = ip->disk_info.size;
    bool valid = ip->disk_info.type == INODE_TYPE_DATA && offset <= size &&
                 bytes <= size - offset;
    inode_unlock(ip);
    if (!valid)
        return 0;

    proc_t *p = myproc();
    mmap_region_t *prev, *next;
    uint64 len = PGROUNDUP(bytes);
    uint64 va = uvm_mmap_find(p->mmap, len, &prev, &next);
    if (!va)
        return 0;
    mmap_region_t *r = mmap_region_alloc();
    if (!r)
        return 0;
    *r = (mmap_region_t){
        .begin = va, .npages = len / PGSIZE, .next = next,
        .perm = PTE_U | PTE_R | (writable ? PTE_W : 0),
        .file = inode_dup(ip), .file_offset = offset, .file_end = offset + bytes
    };
    if (prev)
        prev->next = r;
    else
        p->mmap = r;
    return va;
}

// Used from the user fault handler and syscall argument preparation only.
// A process has a single thread. No lock is needed around this address space.
int uvm_file_fault(uint64 addr, int access)
{
    if (addr < MMAP_BEGIN || addr >= MMAP_END)
        return -1;
    proc_t *p = myproc();
    uint64 va = PGROUNDDOWN(addr);
    mmap_region_t *r = p->mmap;
    while (r && va >= r->begin + (uint64)r->npages * PGSIZE)
        r = r->next;
    if (!r || va < r->begin || !r->file || !(r->perm & access))
        return -1;
    pte_t *pte = vm_getpte(p->pgtbl, va, false);
    if (pte && *pte)
        return -1;  // do not mask protection faults or a failed COW split

    void *page = pmem_alloc(false);
    if (!page)
        return -1;
    uint32 off = r->file_offset + (va - r->begin);
    uint32 n = MIN(PGSIZE, r->file_end - off);
    inode_lock(r->file);
    uint32 got = inode_read_data(r->file, off, n, page, false);
    inode_unlock(r->file);
    // Reject short reads after truncation. pmem_alloc zeroed the final tail.
    if (got != n || vm_mappages(p->pgtbl, va, (uint64)page, PGSIZE, r->perm) < 0) {
        pmem_free((uint64)page, false);
        return -1;
    }
    sfence_vma();
    return 0;
}

// Called from exit before wait_lk, and from exec after publishing the new ELF.
void uvm_put_files(mmap_region_t *head)
{
    for (mmap_region_t *r = head; r; r = r->next) {
        if (r->file) {
            inode_put(r->file);
            r->file = NULL;
        }
    }
}
#endif
