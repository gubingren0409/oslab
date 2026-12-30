#include "help.h"
#include "sys.h"

#define CHECK(c) do { if (!(c)) { fprintf(STDOUT, "KTHREAD_FAIL line %d\n", __LINE__); sys_exit(1); } } while (0)
#define freepages(k) ((int)syscall(SYS_vmstat, k))

static void partial_start(int *fds)
{
    int children = 0;
    for (;;) {
        int pid = sys_fork();
        if (pid < 0)
            break;
        if (!pid)
            sys_exit(17);
        children++;
    }
    CHECK(children > 1);
    unsigned out[2] = {11, 22};
    CHECK(filecrc(fds, out, 1) < 0);
    uint32 status;
    CHECK((int)sys_wait(&status) > 0 && status == 17);
    // Exactly one slot is available. The second spawn must fail, the first
    // must be joined, and no ordinary child may be taken by that join.
    CHECK(filecrc(fds, out, 2) < 0 && out[0] == 11 && out[1] == 22);
    CHECK(!filecrc(fds, out, 1) && out[0] == 0x61edbbd3u);
    for (int i = 1; i < children; i++)
        CHECK((int)sys_wait(&status) > 0 && status == 17);
    CHECK((int)sys_wait(NULL) == -1);
    fprintf(STDOUT, "KTHREAD_PARTIAL_PASS children=%d recovered=1\n", children);
}

void main(int argc, char **argv)
{
    int a = sys_open("/ABCD.txt", OPEN_READ), b = sys_open("/abcd.txt", OPEN_READ);
    int fds[4] = {a, b, b, a};
    unsigned out[4];
    CHECK(a >= 0 && b >= 0 && sys_lseek(a, 4, LSEEK_SET) == 4);
    CHECK(filecrc(fds, out, 0) < 0 && filecrc(fds, out, 5) < 0);
    CHECK(filecrc(fds, (unsigned *)1, 1) < 0 && filecrc((int *)1, out, 1) < 0);
    CHECK(!filecrc(fds, out, 4));  // fill the disk buffer cache first
    int k = freepages(VM_FREE_KERNEL), u = freepages(VM_FREE_USER);
    int pid = sys_fork();
    CHECK(pid >= 0);
    if (!pid)
        sys_exit(91);
    for (int i = 0; i < 8; ++i) {
        CHECK(!filecrc(fds, out, 4));
        CHECK(out[0] == 0x61edbbd3u && out[1] == 0xa579fcbeu);
        CHECK(out[2] == out[1] && out[3] == out[0]);
    }
    uint32 status;
    CHECK((int)sys_wait(&status) == pid && status == 91 && (int)sys_wait(NULL) == -1);
    if (argc == 2 && !strncmp(argv[1], "check", 6))
        partial_start(fds);
    file_stat_t st;
    CHECK(!sys_fstat(a, &st) && st.offset == 4);
    CHECK(!sys_close(b) && filecrc(fds, out, 2) < 0);
    CHECK(!sys_close(a));
    CHECK(freepages(VM_FREE_KERNEL) == k && freepages(VM_FREE_USER) == u);
    fprintf(STDOUT, "KTHREAD_PASS workers=4 rounds=8 offset=4 child=91 restored=1\n");
    sys_exit(0);
}
