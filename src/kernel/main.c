#include "arch/mod.h"
#include "lib/mod.h"
#ifdef LAB1_DTB
#include "boot/bootinfo.h"
#endif

// CPU 0完成公共资源初始化后，将该标志发布给其他CPU
volatile static int started = 0;

#ifdef LAB1_UEFI
static uint64 map_entries;
#endif

void main(void)
{
    int cpuid = mycpuid();

    if (cpuid == 0)
    {
        print_init();
#ifdef LAB1_UEFI
        printf("UEFI_KERNEL_PASS map_entries=%d\n", (int)map_entries);
#endif
#ifdef LAB1_DTB
        printf("DTB cpu_nodes=%d ram=%x size=%dMiB uart=%x\n",
               (int)boot_info.cpus, boot_info.ram_base,
               (int)(boot_info.ram_size >> 20), boot_info.uart);
#endif
        printf("cpu %d is booting!\n", cpuid);

        // 保证初始化结果先于started对其他CPU可见
        __sync_synchronize();
        started = 1;
    }
    else
    {
        while (started == 0)
            ;
        __sync_synchronize();
        printf("cpu %d is booting!\n", cpuid);
    }

    while (1)
        asm volatile("wfi");
}

#ifdef LAB1_UEFI
void efi_start(const BootInfo *info, uint64 entries)
{
    boot_info = *info;
    map_entries = entries;
    main();
}
#endif
