#include "sys.h"

__attribute__((section(".text.entry"), noreturn)) int main(void)
{
    volatile unsigned long cookie = 0x12345678;
    if (syscall(SYS_helloworld) != 0 || syscall(999) != -1 ||
        syscall(SYS_helloworld) != 0 || cookie != 0x12345678)
        for (;;)
            ;
    /* A fault at zero is the last expected event. It must not replay the ecall. */
    asm volatile("ld zero, 0(zero)" ::: "memory");
    for (;;)
        ;
}
