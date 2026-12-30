#include "help.h"
#include "sys.h"

#define CHECK(c) do { if (!(c)) { fprintf(STDOUT, "MAP_FAIL line %d\n", __LINE__); sys_exit(1); } } while (0)
#define info(a) ((int)syscall(SYS_vmstat, a))
#define page(n) ((n) * PGSIZE)
#define drop(p,n) sys_munmap((uint64)(p), page(n))

static void private_pages(void)
{
    int fd = sys_open("/abcd.txt", OPEN_READ);
    CHECK(fd >= 0 && sys_lseek(fd, 10, LSEEK_SET) == 10);
    CHECK(!mapfile(fd, 0, 0, 0) && !mapfile(fd, 1, 5, 0));
    CHECK(!mapfile(fd, 0, 13001, 0) && !mapfile(fd, 0, 1, 2));
    CHECK(!mapfile(fd, ~4095UL, 1024, 0) && !mapfile(-1, 0, 1, 0));
    int start = info(VM_FREE_USER);
    volatile char *p = mapfile(fd, 0, 13000, MAP_FILE_PRIVATE);
    CHECK(p && info(p) == -1 && info(VM_FREE_USER) == start);
    CHECK(p[0] == 'a' && p[12999] == 'z' && !p[13000] && !p[page(4)-1]);
    int used = start - info(VM_FREE_USER);
    CHECK(used == 2 && info(p + page(1)) == -1 && info(p + page(2)) == -1);
    file_stat_t st;
    CHECK(!sys_fstat(fd, &st) && st.offset == 10 && !sys_close(fd));
    fprintf(STDOUT, "map bytes=13000 reserved=4 resident=%d zero_tail=1\n", used);
    p[0] = 'X';
    int pid = sys_fork();
    CHECK(pid >= 0);
    if (!pid) {
        CHECK(p[0] == 'X' && info(p+page(1)) == -1);
        p[0] = 'Y';
        p[page(1)] = 'Z';
        CHECK(p[page(1)+1] == 'a'+(PGSIZE+1)%26);
        CHECK(!drop(p+page(1), 1));
        CHECK(p[page(2)] == 'a'+page(2)%26);
        sys_exit(33);
    }
    CHECK((int)sys_wait((uint32 *)(p+PGSIZE)) == pid);
    CHECK(*(volatile uint32 *)(p+PGSIZE) == 33 && p[0] == 'X');
    CHECK(!drop(p+page(1), 1) && drop(p, 4) != 0 && info(p) != -1);
    CHECK(p[page(2)] == 'a'+page(2)%26);
    uint64 gap = sys_mmap((uint64)(p+PGSIZE), PGSIZE);
    CHECK(gap == (uint64)(p+PGSIZE) && *(volatile char *)gap == 0);
    CHECK(!drop(p, 4) && info(VM_FREE_USER) == start);

    fd = sys_open("/abcd.txt", OPEN_READ);
    char data;
    CHECK(fd >= 0 && sys_read(fd, 1, &data) == 1 && data == 'a');
    p = mapfile(fd, PGSIZE, 100, MAP_FILE_PRIVATE);
    // Write into an unfaulted destination backed by the same inode.
    CHECK(p && sys_read(fd, 1, (void *)p) == 1 && p[0] == 'b');
    CHECK(p[1] == 'a'+(PGSIZE+1)%26 && !p[100]);
    CHECK(!drop(p, 1) && !sys_close(fd));
}

static void lifetime(bool negative)
{
    // Reserve a private test directory; never overwrite an existing file.
    CHECK(!sys_mkdir("/map.tmp"));
    char *path = "/map.tmp/data";
    int fd = sys_open(path, OPEN_CREATE | OPEN_READ | OPEN_WRITE);
    char name[] = "/ABCD.txt";
    CHECK(fd >= 0 && sys_write(fd, sizeof(name), name) == sizeof(name));
    char *p = mapfile(fd, 0, sizeof(name), MAP_FILE_RO);
    CHECK(p && !sys_unlink(path) && !sys_close(fd));
    fd = sys_open(p, OPEN_READ);  // lazy input string after unlink and close
    CHECK(fd >= 0 && sys_read(fd, 1, p) == 0 && p[0] == '/');
    CHECK(!sys_close(fd));
    if (negative) {
        fprintf(STDOUT, "MAP_EXPECT_RO_FAULT\n");
        int pid = sys_fork();
        CHECK(pid >= 0);
        if (!pid) {
            *(volatile char *)p = 'z';
            sys_exit(2);
        }
        uint32 rc;
        CHECK((int)sys_wait(&rc) == pid && rc == (uint32)-1 && p[0] == '/');
        fprintf(STDOUT, "MAP_RO_FAULT_PASS\n");
    }
    int child = sys_fork();
    CHECK(child >= 0);
    if (!child) {
        char *args[] = {"maptest", "after-exec", NULL};
        sys_exec("/maptest", args);
        sys_exit(1);
    }
    uint32 status;
    CHECK((int)sys_wait(&status) == child && !status && !drop(p, 1));
    fd = sys_open(path, OPEN_CREATE | OPEN_READ | OPEN_WRITE);
    CHECK(fd >= 0 && sys_write(fd, sizeof(name), name) == sizeof(name));
    p = mapfile(fd, 0, sizeof(name), MAP_FILE_PRIVATE);
    int w = sys_open(path, OPEN_WRITE | OPEN_TRUNC);
    CHECK(p && w >= 0 && !sys_close(w));
    // A truncated source cannot populate a partial PTE or lose a user page.
    int start = info(VM_FREE_USER);
    CHECK(sys_write(fd, 1, p) == 0 && info(p) == -1 && info(VM_FREE_USER) == start);
    CHECK(!drop(p, 1) && !sys_close(fd) && !sys_unlink(path) && !sys_unlink("/map.tmp"));
}

static void capacity(void)
{
    int fd = sys_open("/abcd.txt", OPEN_READ);
    int before = info(VM_FREE_USER);
    char *p = mapfile(fd, 0, page(3), MAP_FILE_PRIVATE);
    CHECK(p && p[0] == 'a');
    for (int i = 0; i < 255; i++)
        CHECK(mapfile(fd, 0, 1, MAP_FILE_RO) == p+page(i+3));
    CHECK(!mapfile(fd, 0, 1, MAP_FILE_RO));
    CHECK(drop(p+PGSIZE, 1) != 0 && info(p) == (VM_WRITE | 1));
    // Leave 126 nodes free. A partial fork must roll them all back.
    CHECK(!drop(p+page(132), 126));
    int k = info(VM_FREE_KERNEL);
    CHECK((int)sys_fork() == -1 && info(p) == (VM_WRITE | 1));
    CHECK(info(VM_FREE_KERNEL) == k && info(VM_FREE_USER) == before-1);
    for (int i = 0; i < 126; i++)
        CHECK(mapfile(fd, 0, 1, MAP_FILE_RO) == p+page(132+i));
    CHECK(!drop(p, 258) && !sys_close(fd) && info(VM_FREE_USER) == before);
    fprintf(STDOUT, "MAP_POOL_PASS regions=256 rollback=126\n");
}

void main(int argc, char **argv)
{
    if (argc == 2 && !strncmp(argv[1], "after-exec", 11)) {
        CHECK(info(MMAP_BEGIN) == -1 && drop(MMAP_BEGIN, 1) != 0);
        sys_exit(0);
    }
    bool check = argc == 2 && !strncmp(argv[1], "check", 6);
    private_pages();
    lifetime(check);
    if (check)
        capacity();
    fprintf(STDOUT, "MAP_PASS private=1 split=1 close_unlink=1 same_inode=1\n");
    sys_exit(0);
}
