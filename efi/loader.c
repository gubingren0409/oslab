/* RV64 subset of EFI_SYSTEM_TABLE and EFI_BOOT_SERVICES used by this loader. */
#include "src/kernel/boot/bootinfo.h"

asm(".pushsection .payload,\"a\"\n.incbin \"target/efi/kernel.bin\"\n.popsection");
extern const uint8 kernel_start[], kernel_end[];

typedef struct {
    uint64 header[3];
    void *tpl[2];
    uint64 (*alloc_pages)(uint32, uint32, uint64, uint64 *);
    uint64 (*free_pages)(uint64, uint64);
    uint64 (*get_map)(uint64 *, void *, uint64 *, uint64 *, uint32 *);
    void *other[21];
    uint64 (*exit_boot)(void *, uint64);
} BootServices;

typedef struct { uint32 guid[4]; const uint8 *table; } Config;
typedef struct {
    uint64 header[3], vendor, revision, input_handle, input, output_handle;
    struct { void *reset; uint64 (*puts)(void *, const uint16 *); } *output;
    void *error_handle, *error, *runtime;
    BootServices *boot;
    uint64 count;
    Config *config;
} SystemTable;

_Static_assert(__builtin_offsetof(SystemTable, boot) == 96, "RV64 system table");
_Static_assert(__builtin_offsetof(BootServices, exit_boot) == 232, "RV64 boot services");

static const uint8 *device_tree(SystemTable *st)
{
    /* EFI_DTB_TABLE_GUID, in little-endian memory order. */
    for (uint64 i = 0; i < st->count; i++) {
        const Config *entry = st->config + i;
        const uint32 *g = entry->guid;
        if (g[0] == 0xb1b621d5 && g[1] == 0x41a5f19c &&
            g[2] == 0x15d90b83 && g[3] == 0xe0aa692c)
            return entry->table;
    }
    return NULL;
}

#define EFI_ERROR(n) ((1ull << 63) | (n))
#define PAGES 16

__attribute__((section(".entry")))
uint64 efi_main(void *handle, SystemTable *st)
{
    BootInfo info;
    if (!boot_probe(device_tree(st), &info) || info.cpus != 1 || info.uart != 0x10000000)
        return EFI_ERROR(3);  /* unsupported platform */

    BootServices *bs = st->boot;
    uint64 addr = 0x80600000;
    uint64 err = bs->alloc_pages(2, 1, PAGES, &addr);  /* AllocateAddress, EfiLoaderCode */
    if (err) return err;

    uint8 *dest = (uint8 *)addr;
    for (uint64 i = 0; i < PAGES * 4096; i++)
        dest[i] = i < (uint64)kernel_end - (uint64)kernel_start ? kernel_start[i] : 0;
    st->output->puts(st->output, u"ECNU EFI: kernel loaded\r\n");

    /* Last map and exit must stay adjacent. On a stale key get a fresh map. */
    uint64 map[2048], size, key, stride;
    uint32 version;
    for (int i = 0; i < 2; i++) {
        size = sizeof(map);
        err = bs->get_map(&size, map, &key, &stride, &version);
        if (err) break;
        err = bs->exit_boot(handle, key);
        if (!err) {
            asm volatile("fence.i" ::: "memory");
            ((void (*)(const BootInfo *, uint64))addr)(&info, size / stride);
            __builtin_unreachable();
        }
        if (err != EFI_ERROR(2)) break;
    }
    bs->free_pages(addr, PAGES);
    return err;
}
