#include "help.h"
#include "sys.h"
#include "procinfo.h"

#define CHECK(c) do { if (!(c)) { fprintf(STDOUT, "SCHED_FAIL line %d\n", __LINE__); sys_exit(255); } } while (0)

static struct sched_info current(void)
{
    struct proc_info p;
    CHECK(syscall(SYS_ps, -1, &p) == 1 && p.pid == sys_getpid());
    struct sched_info s = p.sched;
    CHECK(s.ticks == s.charged[0] + s.charged[1] + s.charged[2]);
    return s;
}

static struct sched_info busy(unsigned ticks)
{
    volatile unsigned work = 1;
    struct sched_info s;
    do {
        for (int i = 0; i < 16384; ++i)
            work = work * 1664525u + 1013904223u;
        s = current();
    } while (s.ticks < ticks);
    return s;
}

static void policy(bool rr)
{
    // A lone CPU-bound worker reveals the quanta without queue contention.
    struct sched_info s = busy(7);
    fprintf(STDOUT, "cpu q0=%d q1=%d q2=%d runs=%d demotions=%d\n",
            s.charged[0], s.charged[1], s.charged[2], s.dispatches, s.demotions);
    if (rr) {
        CHECK(s.charged[0] == s.ticks && !s.demotions && s.dispatches >= s.ticks);
    } else {
        CHECK(s.charged[0] == 1 && s.charged[1] == 2 && s.charged[2] >= 4);
        CHECK(s.level == 2 && s.demotions == 2 && s.dispatches >= 4);
    }
    // Printing may block on the console. Charge enough CPU time again before sleep.
    s = busy(current().ticks + 3);
    CHECK(!sys_sleep(1));
    struct sched_info awake = current();
    CHECK(rr ? !awake.promotions : awake.promotions > s.promotions);
    fprintf(STDOUT, "wake level=%d promotions=%d\n", awake.level, awake.promotions);
    sys_exit(0);
}

void main(int argc, char **argv)
{
    bool rr = argc == 2 && !strncmp(argv[1], "rr", 3);
    bool stress = argc == 2 && !strncmp(argv[1], "stress", 7);
    int workers = stress ? 22 : 5;
    CHECK(syscall(SYS_ps, -2, 0) < 0 && syscall(SYS_ps, -1, 1) < 0);
    int pid = sys_fork();
    CHECK(pid >= 0);
    if (!pid)
        policy(rr);
    uint32 status;
    CHECK((int)sys_wait(&status) == pid && status == 0);
    int k = syscall(SYS_vmstat, VM_FREE_KERNEL), u = syscall(SYS_vmstat, VM_FREE_USER);
    for (int i = 0; i < workers; ++i) {
        pid = sys_fork();
        CHECK(pid >= 0);
        if (!pid) {
            struct sched_info s = busy(stress ? 6 : 4);
            CHECK(s.dispatches && s.charged[0]);
            sys_exit(s.boosts);
        }
    }
    unsigned boosted = 0;
    for (int i = 0; i < workers; ++i) {
        CHECK((int)sys_wait(&status) > 0 && status < 255);
        boosted += status;
    }
    CHECK((int)sys_wait(NULL) == -1);
    CHECK(syscall(SYS_vmstat, VM_FREE_KERNEL) == k && syscall(SYS_vmstat, VM_FREE_USER) == u);
    if (rr) {
        CHECK(boosted == 0);
        fprintf(STDOUT, "RR_PASS workers=%d restored=1\n", workers);
    } else {
        fprintf(STDOUT, "MLFQ_PASS workers=%d boosts=%d restored=1\n", workers, boosted);
    }
    sys_exit(0);
}
