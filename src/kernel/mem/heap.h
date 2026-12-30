#pragma once
#include "mod.h"

/* The optional heap owns whole order-0 buddy blocks. */
void heap_init(void);
void *heap_alloc(uint32 bytes);
bool heap_free(void *obj);
