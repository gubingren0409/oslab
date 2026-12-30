#include "heap.h"
#include "buddy.h"

typedef struct page {
    struct page *next;
    uint64 used;
} page_t;

static page_t *pages[5];  // 64, 128, 256, 512, 1024
static spinlock_t heap_lock;

void heap_init(void)
{
    spinlock_init(&heap_lock, "heap");
}

/* At most 63 objects fit on one page. The first 16 bytes own the bitmap. */
void *heap_alloc(uint32 bytes)
{
    if (!bytes || bytes > 1024)
        return NULL;

    int c = 0;
    while ((64U << c) < bytes)
        c++;
    uint32 size = 64U << c;
    uint64 full = (1ULL << ((PGSIZE - sizeof(page_t)) / size)) - 1;

    spinlock_acquire(&heap_lock);
    page_t *page = pages[c];
    while (page && page->used == full)
        page = page->next;
    if (!page) {
        page = buddy_alloc(0);
        if (!page) {
            spinlock_release(&heap_lock);
            return NULL;
        }
        page->next = pages[c];
        pages[c] = page;
    }
    int slot = 0;
    while (page->used & (1ULL << slot))
        slot++;
    page->used |= 1ULL << slot;
    spinlock_release(&heap_lock);

    void *p = (uint8 *)(page + 1) + size * slot;
    memset(p, 0, size);
    return p;
}

bool heap_free(void *obj)
{
    page_t *page = (page_t *)((uint64)obj & ~(uint64)(PGSIZE - 1));
    spinlock_acquire(&heap_lock);
    // Establish membership before reading the header of an arbitrary address.
    for (int c = 0; c < 5; c++) {
        page_t **link = &pages[c];
        while (*link && *link != page)
            link = &(*link)->next;
        if (!*link)
            continue;
        uint32 size = 64U << c;
        uint64 off = (uint64)obj - (uint64)(page + 1);
        if (off > PGSIZE - sizeof(page_t) - size || off % size)
            break;
        uint64 bit = 1ULL << (off / size);
        if (!(page->used & bit))
            break;
        page->used &= ~bit;
        bool empty = !page->used;
        if (empty)
            *link = page->next;
        spinlock_release(&heap_lock);
        if (empty)
            assert(buddy_free(page, 0), "heap: page owner");
        return true;
    }
    spinlock_release(&heap_lock);
    return false;
}
