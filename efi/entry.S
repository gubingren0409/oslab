# Single hart on QEMU virt. OpenSBI is already in M-mode. Do not read mhartid.
.section .entry,"ax"
.globl _efi_kernel
_efi_kernel:
    csrw sie, zero
    csrw satp, zero
    sfence.vma
    lla sp, kernel_stack_top
    li tp, 0
    tail efi_start
