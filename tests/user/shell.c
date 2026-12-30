#include "sys.h"

/* Keep initcode small. The shell itself is an ELF loaded from the disk. */
__attribute__((section(".text.entry"))) int main(void)
{
    char *args[] = {"sh", 0};
    syscall(SYS_exec, "/sh", args);
    char msg[] = "Cannot load /sh from this image\n";
    syscall(SYS_write, 2, sizeof(msg) - 1, msg);
    syscall(SYS_exit, 1);
    return 1;
}
