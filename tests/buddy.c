#include "src/kernel/mem/buddy.h"
#include "extra.h"

static void *pages[BUDDY_PAGES];
static unsigned ready, finished, owners[BUDDY_PAGES];

static void fragment(void)
{
    for (int i = 0; i < BUDDY_PAGES; i++) {
        pages[i] = buddy_alloc(0);
        assert(pages[i] == (void *)(PHYS_MEM_END - BUDDY_SIZE + i * PGSIZE), "buddy: order 0");
        *(uint8 *)pages[i] = 1;
    }
    assert(!buddy_alloc(0), "buddy: exhausted");
    assert(!buddy_free(pages[0], 1), "buddy: wrong order");
    assert(!buddy_free((uint8 *)pages[0] + 1, 0), "buddy: misaligned");
    for (int i = 0; i < BUDDY_PAGES; i += 2)
        assert(buddy_free(pages[i], 0), "buddy: free even");
    assert(!buddy_free(pages[0], 0), "buddy: double free");
    assert(!buddy_alloc(1), "buddy: fragmented");
    for (int i = BUDDY_PAGES-1; i > 0; i -= 2)
        assert(buddy_free(pages[i], 0), "buddy: free odd");
    uint8 *whole = buddy_alloc(BUDDY_MAX);
    assert(whole && !buddy_alloc(0), "buddy: coalescing");
    for (int i = 0; i < BUDDY_SIZE; i++)
        assert(!whole[i], "buddy: zero");
    assert(buddy_free(whole, BUDDY_MAX), "buddy: free arena");
    printf("BUDDY_SERIAL_PASS pages=512 isolated=256 merged=512\n");
}

void buddy_test(void)
{
    uint32 id = mycpuid();
    if (!id) {
        fragment();
        heap_serial_test();
    }
    __atomic_add_fetch(&ready, 1, __ATOMIC_SEQ_CST);
    while (__atomic_load_n(&ready, __ATOMIC_SEQ_CST) != NCPU)
        ;

    for (int i = 0; i < 256; i++) {
        uint32 order = (i + id) % 7, count = 1U << order;
        uint8 *block = buddy_alloc(order);
        assert(block && !((uint64)block % (PGSIZE * count)), "buddy: aligned block");
        uint32 begin = ((uint64)block - (PHYS_MEM_END - BUDDY_SIZE)) / PGSIZE;
        assert(begin + count <= BUDDY_PAGES, "buddy: range");
        for (int j = 0; j < count; j++) {
            assert(__sync_bool_compare_and_swap(&owners[begin+j], 0, id+1), "buddy: overlap");
            assert(block[j*PGSIZE] == 0, "buddy: reused content");
            block[j*PGSIZE] = id + 1;
        }
        for (int j = 0; j < count; j++) {
            assert(block[j*PGSIZE] == id+1, "buddy: overwritten");
            assert(__sync_bool_compare_and_swap(&owners[begin+j], id+1, 0), "buddy: owner");
        }
        assert(buddy_free(block, order), "buddy: release");
    }
    heap_parallel_test(id);
    if (__atomic_add_fetch(&finished, 1, __ATOMIC_SEQ_CST) == NCPU) {
        void *whole = buddy_alloc(BUDDY_MAX);
        assert(whole && buddy_free(whole, BUDDY_MAX), "buddy: final capacity");
        printf("HEAP_PASS harts=%d allocations=%d recovered=512\n", NCPU, 1280*NCPU);
        printf("BUDDY_PASS harts=%d rounds=%d recovered=512\n", NCPU, 256*NCPU);
    }
}
