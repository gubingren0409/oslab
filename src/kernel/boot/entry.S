# kernel.ld 将_entry作为整个OS的起点放置到0x80000000处
# qemu会自动跳转到0x80000000处并开始执行
# 注意: 此时是M-mode

.section .text
.global _entry
_entry:
        # CPU_stack 定义于start.c中
        # sp = CPU_stack + ((hartid + 1) * 4096)
        # 将sp置于当前CPU的内核栈的栈顶
        la sp, CPU_stack
        csrr t0, mhartid
        addi t0, t0, 1
        slli t0, t0, 12
        add sp, sp, t0
        # QEMU virt passes the DTB in a1. Give start() its address in a0.
        mv a0, a1
        # 跳转到start
        call start
spin:
        j spin
