#include "help.h"
#include "sys.h"

#define CHECK(c) do { if (!(c)) { fprintf(STDOUT, "PIPE_FAIL line %d\n", __LINE__); sys_exit(1); } } while (0)
enum { WRITERS = 3, ROUNDS = 64, RECORD = 73 };

static void join(void)
{
    uint32 status;
    CHECK((int)sys_wait(&status) > 0 && status == 0);
}

static void stream(void)
{
    int fd[2];
    CHECK(!sys_pipe(fd));
    for (int i = 0; i < WRITERS; i++) {
        int pid = sys_fork();
        CHECK(pid >= 0);
        if (!pid) {
            char record[RECORD];
            CHECK(!sys_close(fd[0]));
            CHECK(sys_dup2(fd[1], 9) == 9 && !sys_close(fd[1]));
            for (int j = 0; j < ROUNDS; j++) {
                memset(record, 'a' + i, RECORD);
                record[1] = j;
                CHECK(sys_write(9, RECORD, record) == RECORD);
            }
            // exit must close the last inherited writer without explicit close.
            sys_exit(0);
        }
    }
    CHECK(!sys_close(fd[1]));
    int seen[WRITERS] = {0};
    char record[RECORD];
    for (int i = 0; i < WRITERS * ROUNDS; i++) {
        int pos = 0;
        while (pos < RECORD) {
            int n = sys_read(fd[0], RECORD-pos, record+pos);
            CHECK(n > 0 && n <= RECORD-pos);
            pos += n;
        }
        int writer = record[0]-'a';
        CHECK(writer >= 0 && writer < WRITERS && record[1] == seen[writer]++);
        for (int j = 2; j < RECORD; j++)
            CHECK(record[j] == record[0]);
    }
    CHECK(!sys_read(fd[0], 1, record) && !sys_close(fd[0]));
    for (int i = 0; i < WRITERS; i++) {
        CHECK(seen[i] == ROUNDS);
        join();
    }
}

static void close_reader(void)
{
    int fd[2];
    CHECK(!sys_pipe(fd));
    int pid = sys_fork();
    CHECK(pid >= 0);
    if (!pid) {
        char block[1024];
        memset(block, 'X', sizeof(block));
        CHECK(!sys_close(fd[0]));
        // The parent consumes one byte then closes. The rest cannot fit.
        unsigned n = sys_write(fd[1], sizeof(block), block);
        CHECK(n >= 1 && n < sizeof(block));
        CHECK(!sys_write(fd[1], 1, block));
        sys_exit(0);
    }
    CHECK(!sys_close(fd[1]));
    char c;
    CHECK(sys_read(fd[0], 1, &c) == 1 && c == 'X');
    CHECK(!sys_close(fd[0]));
    join();
}

static void limits(void)
{
    int fd[2] = {-1, -1};
    CHECK(syscall(SYS_pipe, 1) < 0 && sys_dup2(-1, 0) < 0 && sys_dup2(1, 10) < 0);
    for (int i = 3; i <= 8; ++i)
        CHECK((int)sys_dup(STDOUT) == i);
    CHECK(sys_pipe(fd) < 0 && fd[0] == -1 && fd[1] == -1);
    for (int i = 3; i <= 8; ++i)
        CHECK(!sys_close(i));
    CHECK(!sys_pipe(fd) && fd[0] == 3 && fd[1] == 4);
    file_stat_t st;
    dentry_t de;
    CHECK((int)sys_fstat(3, &st) == -1 && (int)sys_lseek(3, 0, 0) == -1);
    CHECK((int)sys_get_dentries(3, &de, sizeof(de)) == -1);
    CHECK(sys_dup2(4, 4) == 4 && !sys_write(3, 1, "x") && !sys_read(4, 1, &st));
    CHECK(!sys_read(3, 0, NULL) && !sys_write(4, 0, NULL));
    CHECK(!sys_write(4, 1, (void *)1) && sys_write(4, 1, "z") == 1);
    CHECK(sys_dup2(3, 4) == 4);
    char c;
    CHECK(sys_read(4, 1, &c) == 1 && c == 'z' && !sys_read(3, 1, &c));
    CHECK(!sys_close(3) && !sys_close(4));
}

void main(void)
{
    int k = syscall(SYS_vmstat, VM_FREE_KERNEL), u = syscall(SYS_vmstat, VM_FREE_USER);
    limits();
    stream();
    close_reader();
    for (int i = 0; i < 128; i++) {
        int fd[2];
        CHECK(!sys_pipe(fd) && !sys_close(fd[0]) && !sys_close(fd[1]));
    }
    CHECK(syscall(SYS_vmstat, VM_FREE_KERNEL) == k && syscall(SYS_vmstat, VM_FREE_USER) == u);
    fprintf(STDOUT, "PIPE_PASS records=%d bytes=%d eof=1 close=1 restored=1\n",
            WRITERS*ROUNDS, WRITERS*ROUNDS*RECORD);
    sys_exit(0);
}
