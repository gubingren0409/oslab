#pragma once
#include "../arch/type.h"

/* Values only. The S-mode display keeps no reference into the firmware DTB. */
typedef struct {
    uint32 cpus;
    uint64 ram_base, ram_size, uart;
} BootInfo;

extern BootInfo boot_info;
bool boot_probe(const uint8 *blob, BootInfo *info);
