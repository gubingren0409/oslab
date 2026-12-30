/* Same layout as the normal kernel, placed in pages claimed from firmware. */
OUTPUT_ARCH("riscv")
ENTRY(_efi_kernel)
SECTIONS {
    . = 0x80600000;
    .text : { KEEP(*(.entry)) *(.text .text.*) }
    .rodata : { *(.srodata* .rodata*) }
    .data : { *(.sdata* .data*) }
    .bss : { *(.sbss* .bss*) }
    . = ALIGN(16) + 4096;
    kernel_stack_top = .;
    ASSERT(. <= 0x80610000, "kernel + stack exceed EFI allocation")
}
