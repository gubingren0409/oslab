#include "stream.h"

static char line[16384];

static int match(char *pattern, int size, int n)
{
    for (int i = 0; i + size <= n; ++i)
        if (!strncmp(line+i, pattern, size))
            return stdout(line, n) == n ? 1 : -1;
    return 0;
}

void main(int argc, char **argv)
{
    int fd = argc == 2 || argc == 3 ? input_fd(argv[2]) : -1;
    if (fd < 0) {
        fprintf(STDERR, "usage: grep TEXT [FILE] or command | grep TEXT\n");
        sys_exit(2);
    }
    int size = strlen(argv[1]), used = 0, found = 0;
    char buf[512];
    int n;
    while ((n = sys_read(fd, sizeof(buf), buf))) {
        for (int i = 0; i < n; i++) {
            if (used == sizeof(line)) {
                fprintf(STDERR, "grep: line exceeds 16 KiB\n");
                sys_exit(2);
            }
            line[used++] = buf[i];
            if (buf[i] == '\n') {
                int rc = match(argv[1], size, used);
                if (rc < 0)
                    sys_exit(2);
                found |= rc;
                used = 0;
            }
        }
    }
    if (used) {
        int rc = match(argv[1], size, used);
        if (rc < 0)
            sys_exit(2);
        found |= rc;
    }
    sys_exit(!found);
}
