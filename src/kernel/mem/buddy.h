#pragma once
#include "mod.h"

/* Optional Lab2 exercise. Orders count powers of two of 4 KiB pages. */
#define BUDDY_MAX 9
#define BUDDY_PAGES (1U << BUDDY_MAX)
#define BUDDY_SIZE (BUDDY_PAGES * PGSIZE)

void buddy_init(uint64 base);
void *buddy_alloc(uint32 order);
bool buddy_free(void *p, uint32 order);
void buddy_test(void);
