#include "help.h"
#include "sys.h"

static int run(char *path)
{
    char *args[] = {path, NULL};
    int pid = sys_fork();
    if (pid < 0)
        return -1;
    if (!pid) {
        sys_exec(path, args);
        sys_exit(127);
    }
    uint32 status;
    return (int)sys_wait(&status) == pid && status == 0 ? 0 : -1;
}

void main(void)
{
    char *tools[] = {"/cowtest", "/maptest", "/schedtest", "/pipetest", "/iotest", "/ktest", "/fattest"};
    int free = syscall(SYS_vmstat, VM_FREE_USER);
    for (int i = 0; i < sizeof(tools)/sizeof(tools[0]); i++) {
        fprintf(STDOUT, "\n[%d] %s\n", i+1, tools[i]);
        if (run(tools[i]) < 0 || syscall(SYS_vmstat, VM_FREE_USER) != free) {
            fprintf(STDOUT, "DEMO_FAIL %s\n", tools[i]);
            sys_exit(1);
        }
    }
    fprintf(STDOUT, "\nDEMO_PASS checks=7 user_pages_restored=1\n");
    sys_exit(0);
}
