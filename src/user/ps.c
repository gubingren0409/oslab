#include "help.h"
#include "sys.h"
#include "procinfo.h"

void main(void)
{
    static const char *state[] = {"unused","new","sleep","ready","run","zombie"};
    struct proc_info p;
    int next = 0;
    fprintf(STDOUT, "PID STATE Q TICKS RUNS NAME\n");
    while ((next = syscall(SYS_ps, next, &p)) > 0) {
        fprintf(STDOUT, "%d %s %d %d %d %s\n", p.pid, state[p.state],
                p.sched.level, p.sched.ticks, p.sched.dispatches, p.name);
    }
    sys_exit(next < 0);
}
