#pragma once
#include "help.h"

/* This console has no Ctrl-D. Accept files and pipes, not an endless device. */
static int input_fd(char *path)
{
    int fd = path ? (int)sys_open(path, OPEN_READ) : STDIN;
    if (fd < 0)
        return -1;
    file_stat_t st;
    if (sys_fstat(fd, &st))
        return path ? -1 : STDIN;  // pipes deliberately have no inode
    return st.type == TYPE_DATA ? fd : -1;
}
