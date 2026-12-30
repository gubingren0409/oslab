#include "src/kernel/mem/buddy.h"
#include "src/kernel/mem/heap.h"

static void *objects[3 * BUDDY_PAGES];

void heap_serial_test(void)
{
    heap_init();
    assert(!heap_alloc(0) && !heap_alloc(1025), "heap: size");
    for (int i = 0; i < 64; i++) {
        objects[i] = heap_alloc(34);
        assert(objects[i] && (uint64)objects[i] % 16 == 0, "heap: alignment");
        assert(((uint64)objects[i]/PGSIZE == (uint64)objects[0]/PGSIZE) == (i < 63),
               "heap: page packing");
        *(uint8 *)objects[i] = i;
    }
    assert(!heap_free((uint8 *)objects[2]+1), "heap: interior pointer");
    assert(heap_free(objects[2]) && !heap_free(objects[2]), "heap: double free");
    objects[2] = heap_alloc(64);
    assert(objects[2] && !*(uint8 *)objects[2], "heap: zero");
    for (int i = 0; i < 64; i++) {
        assert(*(uint8 *)objects[i] == (i == 2 ? 0 : i), "heap: isolation");
        assert(heap_free(objects[i]), "heap: free");
    }
    for (int i = 0; i < 3 * BUDDY_PAGES; i++) {
        objects[i] = heap_alloc(1024);
        assert(objects[i] != NULL, "heap: capacity");
    }
    assert(!heap_alloc(1024) && !heap_alloc(32), "heap: expected exhaustion");
    for (int i = 3 * BUDDY_PAGES; i > 0; i--)
        assert(heap_free(objects[i-1]), "heap: release");
    printf("HEAP_SERIAL_PASS slots64=63 objects1024=1536 exhausted=1\n");
}

void heap_parallel_test(uint32 id)
{
    for (int i = 0; i < 256; i++) {
        uint8 *arr[5];
        for (int c = 0; c < 5; c++) {
            int bytes = (64 << c) - 1;
            arr[c] = heap_alloc(bytes);
            assert(arr[c] && !arr[c][bytes-1], "heap: allocated");
            arr[c][bytes-1] = id + 1;
        }
        for (int c = 4; c >= 0; c--) {
            assert(arr[c][(64 << c) - 2] == id+1, "heap: content");
            assert(heap_free(arr[c]), "heap: parallel release");
        }
    }
}
