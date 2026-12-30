#include "buddy.h"

/* Node 1 covers the arena. -1 marks a direct allocation, 0 a full subtree,
 * otherwise the value is one plus the largest available order underneath. */
static signed char tree[2 * BUDDY_PAGES];
static spinlock_t lock;
static uint64 arena;

void buddy_init(uint64 base)
{
    assert(!(base % BUDDY_SIZE), "buddy: alignment");
    spinlock_init(&lock, "buddy");
    arena = base;
    for (int i = BUDDY_PAGES; i < 2 * BUDDY_PAGES; i++)
        tree[i] = 1;
    for (int i = BUDDY_PAGES - 1; i; i--)
        tree[i] = tree[2*i] + 1;
}

static void update(int i, int order)
{
    while (i > 1) {
        i >>= 1;
        int left = tree[2*i], right = tree[2*i+1];
        int best = left > right ? left : right;
        order++;
        tree[i] = left == order && right == order ? order + 1 : (best > 0 ? best : 0);
    }
}

void *buddy_alloc(uint32 order)
{
    if (order > BUDDY_MAX) return NULL;
    spinlock_acquire(&lock);
    if (tree[1] <= (int)order) {
        spinlock_release(&lock);
        return NULL;
    }
    int i = 1, first = BUDDY_PAGES >> order;
    while (i < first) {
        i *= 2;
        if (tree[i] <= (int)order) i++;
    }
    tree[i] = -1;
    update(i, order);
    spinlock_release(&lock);

    uint32 bytes = PGSIZE << order;
    void *block = (void *)(arena + (i - first) * bytes);
    memset(block, 0, bytes);
    return block;
}

bool buddy_free(void *p, uint32 order)
{
    if (order > BUDDY_MAX) return false;
    uint64 offset = (uint64)p - arena;
    uint32 bytes = PGSIZE << order;
    if (offset >= BUDDY_SIZE || offset % bytes) return false;

    int i = (BUDDY_PAGES >> order) + offset / bytes;
    spinlock_acquire(&lock);
    bool allocated = tree[i] == -1;
    if (allocated) {
        tree[i] = order + 1;
        update(i, order);
    }
    spinlock_release(&lock);
    return allocated;
}
