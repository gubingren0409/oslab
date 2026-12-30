#include "stream.h"

void main(int argc, char **argv)
{
    int fd = argc == 1 || argc == 2 ? input_fd(argv[1]) : -1;
    if (fd < 0) {
        fprintf(STDERR, "usage: wc [FILE] or command | wc\n");
        sys_exit(2);
    }
    char buf[512];
    unsigned lines = 0, words = 0, bytes = 0, n;
    bool inside = false;
    while ((n = sys_read(fd, sizeof(buf), buf))) {
        for (unsigned i = 0; i < n; i++) {
            char c = buf[i];
            bool space = c == ' ' || (c >= '\t' && c <= '\r');
            if (c == '\n')
                lines++;
            if (!space && !inside)
                words++;
            inside = !space;
        }
        bytes += n;
    }
    fprintf(STDOUT, "%d %d %d\n", lines, words, bytes);
    sys_exit(0);
}
