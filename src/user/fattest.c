#include "help.h"
#include "sys.h"

#define CHECK(c) do { if (!(c)) { fprintf(STDOUT, "FAT_FAIL line %d\n", __LINE__); sys_exit(1); } } while (0)

void main(void)
{
    char path[MAXLEN_STR], buf[513];
    CHECK(!sys_chdir("/fat/docs"));
    CHECK(syscall(SYS_getcwd, path, sizeof(path)) >= 0 && !strncmp(path, "/fat/DOCS", sizeof(path)));
    CHECK((int)sys_open("NOTE.TXT", OPEN_WRITE | OPEN_TRUNC) == -1);
    CHECK((int)sys_open("chain.txt", OPEN_WRITE) == -1);
    CHECK((int)sys_open("new", OPEN_CREATE | OPEN_READ) == -1);
    CHECK(sys_unlink("NOTE.TXT") && sys_unlink("/fat") && sys_mkdir("sub"));
    CHECK(sys_link("NOTE.TXT", "/fatlink") && sys_link("/ABCD.txt", "link"));
    int fd = sys_open("ChAiN.TxT", OPEN_READ);
    CHECK(fd >= 0 && sys_write(fd, 1, buf) == 0);
    file_stat_t st;
    CHECK(!sys_fstat(fd, &st) && st.size == 9001 && st.nlink == 1);
    volatile char *map = mapfile(fd, 0, st.size, MAP_FILE_RO);
    CHECK(map != NULL);
    for (unsigned i = 0; i < st.size; ) {
        unsigned n = sys_read(fd, sizeof(buf), buf);
        CHECK(n && n <= sizeof(buf) && n <= st.size-i);
        for (unsigned j = 0; j < n; j++, i++)
            CHECK(buf[j] == 'A'+i%26 && buf[j] == map[i]);
    }
    CHECK(!sys_read(fd, 1, buf) && !sys_close(fd));
    CHECK(!map[9001] && !map[3*PGSIZE-1] && !sys_munmap((uint64)map, 3*PGSIZE));
    CHECK(!sys_chdir(".."));
    fd = sys_open("zero.txt", OPEN_READ);
    CHECK(fd >= 0 && !sys_read(fd, 1, buf) && !sys_close(fd));
    CHECK(!sys_chdir(".."));
    CHECK(syscall(SYS_getcwd, path, sizeof(path)) >= 0 && !strncmp(path, "/", sizeof(path)));
    fprintf(STDOUT, "FAT_PASS bytes=9001 map=3 readonly=1 dotdot=1\n");
    sys_exit(0);
}
