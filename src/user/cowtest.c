#include "help.h"
#include "sys.h"

#define PAGES 128
#define CHECK(c) do { if (!(c)) { fprintf(STDERR, "COW_FAIL line %d\n", __LINE__); sys_exit(1); } } while (0)
#define info(addr) ((int)syscall(SYS_vmstat, addr))

static void writer(volatile uint8 *p, int before, bool eager)
{
    int cost = before - info(VM_FREE_USER);
    int shared = 0;
    for (int i = 0; i < PAGES; ++i) {
        CHECK(p[i * PGSIZE] == (uint8)(i + 1));
        int state = info(p + i * PGSIZE);
        if (state == (VM_COW | 2))
            shared++;
        else
            CHECK(state == (VM_WRITE | 1));
    }
    if (eager) {
        CHECK(shared == 0 && cost >= PAGES && info(writer) == 1);
    } else {
        CHECK(shared == PAGES && cost >= 1 && cost <= 4 && info(writer) == 2);
    }
    fprintf(STDOUT, "fork pages=%d shared=%d extra_user_pages=%d\n", PAGES, shared, cost);
    int free = info(VM_FREE_USER);
    p[0] = 201;
    CHECK(info(p) == (VM_WRITE | 1));
    // A kernel read crosses two page boundaries, without a user store.
    int fd = sys_open("/ABCD.txt", OPEN_READ);
    CHECK(fd >= 0 && sys_read(fd, PGSIZE+2, (void *)(p + 2*PGSIZE - 1)) == PGSIZE+2);
    for (int i = 0; i < PGSIZE+2; ++i)
        CHECK(p[2*PGSIZE - 1 + i] == 'A' + i%26);
    CHECK(!sys_close(fd));
    for (int i = 0; i < 4; i++)
        CHECK(info(p + i*PGSIZE) == (VM_WRITE | 1));
    int delta = free - info(VM_FREE_USER);
    CHECK(delta == (shared ? 4 : 0));
    fprintf(STDOUT, "store=1 read_pages=3 copies=%d\n", delta);

    int pid = sys_fork();
    CHECK(pid >= 0);
    if (!pid) {
        if (!eager)
            CHECK(info(p) == (VM_COW | 2) && info(p + 5*PGSIZE) == (VM_COW | 3));
        p[0] = 107;
        p[5*PGSIZE] = 108;
        CHECK(!sys_munmap((uint64)p + 6*PGSIZE, PGSIZE));
        sys_exit(78);
    }
    // wait writes into a page still shared with our own parent.
    uint32 *status = (uint32 *)(p + 7*PGSIZE);
    CHECK((int)sys_wait(status) == pid && *status == 78);
    CHECK(p[0] == 201 && p[5*PGSIZE] == 6 && p[6*PGSIZE] == 7);
    sys_exit(42);
}

// All children inherit the same pages. A pipe acts as a start gate without
// imposing an order on the stores after release, including the parent's.
static void race(volatile uint8 *p)
{
    enum { WRITERS = 5, ROUNDS = 8, HOT = 64 };
    for (int round = 0; round < ROUNDS; round++) {
        for (int i = 0; i < HOT; ++i)
            p[i*PGSIZE] = i + round;
        int gate[2];
        CHECK(!sys_pipe(gate));
        for (int w = 0; w < WRITERS; w++) {
            int pid = sys_fork();
            CHECK(pid >= 0);
            if (!pid) {
                char go;
                CHECK(!sys_close(gate[1]) && sys_read(gate[0], 1, &go) == 1);
                CHECK(!sys_close(gate[0]) && go == 'x');
                for (int i = 0; i < HOT; ++i) {
                    CHECK(p[i*PGSIZE] == i + round);
                    p[i*PGSIZE] = 100 + w;
                }
                for (int i = HOT-1; i >= 0; --i)
                    CHECK(p[i*PGSIZE] == 100 + w);
                CHECK(!sys_munmap((uint64)p, (HOT/2)*PGSIZE));
                sys_exit(0);
            }
        }
        CHECK(info(p) == (VM_COW | (WRITERS+1)));
        CHECK(!sys_close(gate[0]) && sys_write(gate[1], WRITERS, "xxxxx") == WRITERS);
        CHECK(!sys_close(gate[1]));
        for (int i = 0; i < HOT; ++i)
            p[i*PGSIZE] = 200;
        for (int i = 0; i < WRITERS; ++i) {
            uint32 status;
            CHECK((int)sys_wait(&status) > 0 && status == 0);
        }
        for (int i = 0; i < HOT; ++i)
            CHECK(p[i*PGSIZE] == 200 && info(p+i*PGSIZE) == (VM_WRITE | 1));
    }
    fprintf(STDOUT, "COW_RACE_PASS rounds=%d writers=%d pages=%d\n", ROUNDS, WRITERS+1, HOT);
}

void main(int argc, char **argv)
{
    bool eager = argc == 2 && !strncmp(argv[1], "eager", 6);
    int start = info(VM_FREE_USER);
    volatile uint8 *p = (uint8 *)sys_mmap(0, PAGES * PGSIZE);
    CHECK(p && info(2) == -1 && info(VA_MAX) == -1);
    // File buffers are lazy and remain cached. Charge the two file blocks
    // before the baseline so the assertion measures fork and wait alone.
    int fd = sys_open("/ABCD.txt", OPEN_READ);
    CHECK(fd >= 0 && sys_read(fd, PGSIZE+2, (void *)p) == PGSIZE+2);
    CHECK(!sys_close(fd));
    for (int i = 0; i < PAGES; ++i)
        p[i * PGSIZE] = i + 1;
    int k = info(VM_FREE_KERNEL), u = info(VM_FREE_USER);
    CHECK(u == start - PAGES);
    fprintf(STDOUT, "before fork free_user_pages=%d\n", u);
    int pid = sys_fork();
    CHECK(pid >= 0);
    if (!pid)
        writer(p, u, eager);
    uint32 status;
    CHECK((int)sys_wait(&status) == pid && status == 42);
    fprintf(STDOUT, "wait balance kernel=%d user=%d\n", k-info(VM_FREE_KERNEL), u-info(VM_FREE_USER));
    CHECK(info(VM_FREE_KERNEL) == k && info(VM_FREE_USER) == u);
    for (int i = 0; i < PAGES; ++i)
        CHECK(p[i * PGSIZE] == i + 1 && (info(p + i*PGSIZE) & VM_REFS) == 1);
    if (!eager)
        CHECK(info(p) == (VM_COW | 1));
    p[0] = 23;
    CHECK(info(p) == (VM_WRITE | 1) && info(VM_FREE_USER) == u);
    if (argc == 2 && !strncmp(argv[1], "race", 5)) {
        race(p);
        CHECK(info(VM_FREE_KERNEL) == k && info(VM_FREE_USER) == u);
    }
    CHECK(!sys_munmap((uint64)p, PAGES * PGSIZE));
    CHECK(info(p) == -1 && info(VM_FREE_USER) == start);
    if (eager)
        fprintf(STDOUT, "EAGER_PASS nested=3 independent=1 pages_restored=%d\n", PAGES);
    else
        fprintf(STDOUT, "COW_PASS nested=3 independent=1 last_owner=1 pages_restored=%d\n", PAGES);
    sys_exit(0);
}
