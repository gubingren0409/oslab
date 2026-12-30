#pragma once
#include "src/kernel/arch/type.h"

void large_page_test(void);
void heap_serial_test(void);
void heap_parallel_test(uint32 id);
