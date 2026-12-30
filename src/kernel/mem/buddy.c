#ifdef OSLAB_PLUS
#include "mod.h"

// Off-list block heads are negative, free heads positive, interior pages zero.
// Encoding order+1 keeps free order-0 pages distinct from block interiors.
enum { MAX_ORDER = 10 };
_Static_assert(KERN_PAGES == (1u << MAX_ORDER), "check buddy orders");
struct block {
    struct block *prev, *next;
};
static alloc_region_t *pool;
static struct block *heads[MAX_ORDER+1];
static signed char tags[KERN_PAGES];

static unsigned index_of(uint64 page)
{
    return (page - pool->begin) / PGSIZE;
}

static void insert(uint64 addr, unsigned order)
{
    struct block *b = (void *)addr;
    b->prev = NULL;
    b->next = heads[order];
    if (b->next)
        b->next->prev = b;
    heads[order] = b;
    tags[index_of(addr)] = order+1;
}

static void detach(struct block *b, unsigned order)
{
    if (b->prev)
        b->prev->next = b->next;
    else
        heads[order] = b->next;
    if (b->next)
        b->next->prev = b->prev;
    tags[index_of((uint64)b)] = 0;
}

void buddy_init(alloc_region_t *region)
{
    pool = region;
    // The boundary after the linked kernel is page-aligned, not necessarily
    // 4 MiB aligned. Decompose by absolute physical address without padding.
    for (uint64 addr = pool->begin; addr < pool->end; ) {
        unsigned order = MAX_ORDER;
        while (addr % (PGSIZE << order) || addr + (PGSIZE << order) > pool->end)
            order--;
        insert(addr, order);
        pool->allocable += 1u << order;
        addr += PGSIZE << order;
    }
}

void *pmem_alloc_order(unsigned order)
{
    if (order > MAX_ORDER)
        return NULL;
    spinlock_acquire(&pool->lk);
    unsigned k = order;
    while (k <= MAX_ORDER && !heads[k])
        k++;
    if (k > MAX_ORDER) {
        spinlock_release(&pool->lk);
        return NULL;
    }
    uint64 addr = (uint64)heads[k];
    detach(heads[k], k);
    while (k > order) {
        k--;
        insert(addr + (PGSIZE << k), k);
    }
    tags[index_of(addr)] = -(int)(order+1);
    pool->allocable -= 1u << order;
    spinlock_release(&pool->lk);
    memset((void *)addr, 0, PGSIZE << order);
    return (void *)addr;
}

void pmem_free_order(uint64 addr, unsigned order)
{
    assert(order <= MAX_ORDER && addr >= pool->begin && addr < pool->end &&
           !(addr % (PGSIZE << order)), "buddy: invalid block");
    spinlock_acquire(&pool->lk);
    unsigned idx = index_of(addr);
    assert(tags[idx] == -(int)(order+1), "buddy: wrong order or duplicate free");
    tags[idx] = 0;
    pool->allocable += 1u << order;
    while (order < MAX_ORDER) {
        uint64 other = addr ^ (PGSIZE << order);
        if (other < pool->begin || other >= pool->end ||
            tags[index_of(other)] != order+1)
            break;
        detach((void *)other, order);
        if (other < addr)
            addr = other;
        order++;
    }
    insert(addr, order);
    spinlock_release(&pool->lk);
}

// Largest currently allocatable block, in pages. Does not reserve it.
unsigned pmem_largest(void)
{
    spinlock_acquire(&pool->lk);
    int k = MAX_ORDER;
    while (k >= 0 && !heads[k])
        k--;
    spinlock_release(&pool->lk);
    return k < 0 ? 0 : 1u << k;
}
#endif
