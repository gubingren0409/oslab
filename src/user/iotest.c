#include "help.h"

#define CHECK(c) do { if (!(c)) { fprintf(STDOUT, "IO_FAIL line %d\n", __LINE__); sys_exit(1); } } while (0)
enum { RECORD = 1024, ROUNDS = 24 };
static uint8 buf[RECORD];

static void append(char *path, int id)
{
    int fd = sys_open(path, OPEN_WRITE | OPEN_APPEND);
    CHECK(fd >= 0);
    memset(buf, id, RECORD);
    for (int i = 0; i < ROUNDS; i++) {
        buf[1] = i;
        CHECK(sys_lseek(fd, 0, LSEEK_SET) == 0);
        CHECK(sys_write(fd, RECORD, buf) == RECORD);
    }
    sys_exit(0);
}

void main(void)
{
    char *a = "/io.tmp/log", *b = "/io.tmp/alias";
    CHECK(!sys_mkdir("/io.tmp"));
    CHECK((int)sys_open(a, OPEN_CREATE | OPEN_READ | OPEN_TRUNC) == -1);
    CHECK((int)sys_open(a, OPEN_READ) == -1);
    CHECK((int)sys_open("/dev/null", OPEN_WRITE | OPEN_TRUNC) == -1);
    CHECK((int)sys_open("/io.tmp", OPEN_WRITE | OPEN_APPEND) == -1);
    int fd = sys_open(a, OPEN_CREATE | OPEN_READ);
    CHECK(fd >= 0 && !sys_link(a, b));
    for (int i = 0; i < 2; i++) {
        int pid = sys_fork();
        CHECK(pid >= 0);
        if (!pid)
            append(i ? a : b, i);
    }
    for (int i = 0; i < 2; i++) {
        uint32 status;
        CHECK((int)sys_wait(&status) > 0 && !status);
    }
    file_stat_t before, after;
    CHECK(!sys_fstat(fd, &before) && before.nlink == 2 && before.size == 2*ROUNDS*RECORD);
    int seen[2] = {0};
    for (int i = 0; i < 2*ROUNDS; i++) {
        CHECK(sys_read(fd, RECORD, buf) == RECORD);
        CHECK(buf[0] < 2 && buf[1] == seen[buf[0]]++);
        for (int j = 2; j < RECORD; j++)
            CHECK(buf[j] == buf[0]);
    }
    CHECK(seen[0] == ROUNDS && seen[1] == ROUNDS && !sys_read(fd, 1, buf));
    int w = sys_open(b, OPEN_WRITE | OPEN_TRUNC);
    CHECK(w >= 0 && !sys_fstat(fd, &after) && after.size == 0 && after.nlink == 2);
    CHECK(after.inode_num == before.inode_num && sys_write(w, 3, "new") == 3);
    CHECK(!sys_close(w) && !sys_unlink(b) && !sys_lseek(fd, 0, LSEEK_SET));
    CHECK(sys_read(fd, RECORD, buf) == 3 && !strncmp((char *)buf, "new", 3));
    CHECK(!sys_close(fd) && !sys_unlink(a) && !sys_unlink("/io.tmp"));
    fprintf(STDOUT, "IO_PASS writers=2 records=%d bytes=%d truncate=3 links=2\n",
            2*ROUNDS, 2*ROUNDS*RECORD);
    sys_exit(0);
}
