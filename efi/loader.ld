OUTPUT_ARCH("riscv")
ENTRY(efi_main)
SECTIONS {
    . = 0;
    .text : { KEEP(*(.entry)) *(.text .text.*) }
    .rodata : { *(.srodata* .rodata*) }
    .payload : { kernel_start = .; KEEP(*(.payload)) kernel_end = .; }
    /DISCARD/ : { *(.comment .eh_frame*) }
    ASSERT(efi_main == 0, "UEFI entry must be first")
    ASSERT(kernel_end - kernel_start <= 65536, "payload exceeds EFI allocation")
}
