#include "help.h"
#ifdef OSLAB_PLUS
#include "sys.h"
#include "pipeline.h"
#endif

/* One directory fits in one block. Keep it off the user stack. */
static dentry_t entries[BLOCKSIZE / sizeof(dentry_t)];

#ifndef OSLAB_PLUS
static int split(char *line, char **argv)
{
    int argc = 0;
    while (*line) {
        if (*line == ' ' || *line == '\t') {
            line++;
            continue;
        }
        if (argc == ELF_MAXARGS)
            return -1;
        char quote = (*line == '"' || *line == '\'') ? *line++ : 0;
        argv[argc++] = line;
        while (*line && (quote ? *line != quote : *line != ' ' && *line != '\t'))
            line++;
        if (quote && (!*line || (line[1] && line[1] != ' ' && line[1] != '\t')))
            return -1;
        if (*line)
            *line++ = 0;
    }
    argv[argc] = NULL;
    return argc;
}

#endif

static int list(int fd)
{
    int n = sys_get_dentries(fd, entries, sizeof(entries));
    if (n < 0)
        return -1;
    for (int i = 0; i < n / sizeof(dentry_t); i++)
        fprintf(STDOUT, "%s\n", entries[i].name);
    return 0;
}

static int cat(int fd, uint32 size)
{
    char buf[256];
    while (size) {
        uint32 n = sys_read(fd, size < sizeof(buf) ? size : sizeof(buf), buf);
        if (!n || stdout(buf, n) != n)
            return -1;
        size -= n;
    }
    return 0;
}

static int show(char *cmd, char *path)
{
    int fd = sys_open(path, OPEN_READ);
    if (fd < 0)
        return -1;
    file_stat_t st;
    int rc = -1;
    if (sys_fstat(fd, &st) == 0) {
        if (!strncmp(cmd, "ls", 3))
            rc = list(fd);
        else if (!strncmp(cmd, "stat", 5)) {
            print_fstat(&st, path);
            rc = 0;
        } else if (st.type == TYPE_DATA)
            rc = cat(fd, st.size);
    }
    sys_close(fd);
    return rc;
}

/* The course API has no O_TRUNC. Never leave a stale suffix on an old file. */
static int write_line(char *path, char *text, bool append)
{
    int fd = sys_open(path, OPEN_WRITE | OPEN_CREATE);
    if (fd < 0)
        return -1;
    file_stat_t st;
    int rc = -1;
    if (sys_fstat(fd, &st) == 0 && st.type == TYPE_DATA &&
        (!st.size || (append && sys_lseek(fd, st.size, LSEEK_SET) == st.size))) {
        uint32 n = strlen(text);
        text[n] = '\n';
        rc = sys_write(fd, n + 1, text) == n + 1 ? 0 : -1;
    }
    sys_close(fd);
    return rc;
}

/* The device prefixes every write to fd 2 with ERROR. Emit each message once. */
void failed(char *name)
{
    char suffix[] = " failed\n";
    char line[MAXLEN_STR + sizeof(suffix)];
    int n = strlen(name);
    memmove(line, name, n);
    memmove(line + n, suffix, sizeof(suffix) - 1);
    stderr(line, n + sizeof(suffix) - 1);
}

#ifndef OSLAB_PLUS
static int external(char **argv)
{
    int pid = sys_fork();
    if (pid < 0)
        return -1;
    if (pid == 0) {
        sys_exec(argv[0], argv);
        failed(argv[0]);
        sys_exit(127);
    }
    uint32 status;
    if (sys_wait(&status) != pid)
        return -1;
    fprintf(STDOUT, "exit %d\n", status);
    return 0;
}

#endif

int builtin(int n, char **v)
{
    char *cmd = v[0];
    if (!strncmp(cmd, "help", 5)) {
        fprintf(STDOUT, "pwd | cd DIR | ls [DIR] | mkdir DIR | cat FILE | stat FILE\n"
                "write FILE 'text' (empty file) | append FILE 'text' | ln SRC DST | rm PATH\n"
                "PATH [ARGS...] runs an ELF, e.g. /test_1 hello | exit\n");
#ifdef OSLAB_PLUS
        fprintf(STDOUT, "echo, ps, wc, grep TEXT, free, cowtest, schedtest, pipetest, maptest, iotest, ktest, crc32, fattest, demo\n"
                "up to 4 stages   cat ABCD.txt | wc   ls | grep test > names\n"
                "input <   replace >   append >>   quote literal operators\n");
#endif
        return 0;
    }
#ifdef OSLAB_PLUS
    if (!strncmp(cmd, "echo", 5)) {
        for (int i = 1; i < n; i++)
            fprintf(STDOUT, "%s%s", i > 1 ? " " : "", v[i]);
        return stdout("\n", 1) == 1 ? 0 : -1;
    }
    if (!strncmp(cmd, "free", 5)) {
        fprintf(STDOUT, "free pages: kernel=%d user=%d bytes/page=4096 largest_kernel_block=%d\n",
                (int)syscall(SYS_vmstat, VM_FREE_KERNEL), (int)syscall(SYS_vmstat, VM_FREE_USER),
                (int)syscall(SYS_vmstat, VM_LARGEST_KERNEL));
        return 0;
    }
    if (!strncmp(cmd, "pwd", 4)) {
        char path[MAXLEN_STR + 1];
        if (n != 1 || syscall(SYS_getcwd, path, sizeof(path)) < 0)
            return -1;
        fprintf(STDOUT, "%s\n", path);
        return 0;
    }
    if (!strncmp(cmd, "cat", 4) && n == 1) {
        file_stat_t st;
        if (!sys_fstat(STDIN, &st) && st.type != TYPE_DATA)
            return -1;
        char data[256];
        uint32 bytes;
        while ((bytes = sys_read(STDIN, sizeof(data), data)))
            if (stdout(data, bytes) != bytes)
                return -1;
        return 0;
    }
#else
    if (!strncmp(cmd, "pwd", 4))
        return n == 1 ? sys_print_cwd() : -1;
#endif
    if (!strncmp(cmd, "cd", 3))
        return n == 2 ? sys_chdir(v[1]) : -1;
    if (!strncmp(cmd, "mkdir", 6))
        return n == 2 ? sys_mkdir(v[1]) : -1;
    if (!strncmp(cmd, "ls", 3))
        return n <= 2 ? show(cmd, n == 2 ? v[1] : ".") : -1;
    if (!strncmp(cmd, "stat", 5) || !strncmp(cmd, "cat", 4))
        return n == 2 ? show(cmd, v[1]) : -1;
    if (!strncmp(cmd, "write", 6) || !strncmp(cmd, "append", 7))
        return n == 3 ? write_line(v[1], v[2], cmd[0] == 'a') : -1;
    if (!strncmp(cmd, "ln", 3))
        return n == 3 ? sys_link(v[1], v[2]) : -1;
    if (!strncmp(cmd, "rm", 3))
        return n == 2 ? sys_unlink(v[1]) : -1;
#ifdef OSLAB_PLUS
    return 1;  // external command
#else
    return external(v);
#endif
}

void main(void)
{
    char line[MAXLEN_STR + 1];
    fprintf(STDOUT, "ECNU OSLab shell. Type help.\n");
#ifdef OSLAB_PLUS
    fprintf(STDOUT, "Lab9 extensions   try: demo  (or help for commands)\n");
#endif
    for (;;) {
        fprintf(STDOUT, "oslab$ ");
        int n = stdin(line, sizeof(line));
        if (n <= 0)
            break;
        if (line[n - 1] != '\n') {
            /* Discard the whole overlong line, including any command-like tail. */
            do {
                n = stdin(line, sizeof(line));
            } while (n > 0 && line[n - 1] != '\n');
            fprintf(STDERR, "line too long\n");
            continue;
        }
        line[n - 1] = 0;
#ifdef OSLAB_PLUS
        if (shell_line(line))
            break;
#else
        char *argv[ELF_MAXARGS + 1];
        int argc = split(line, argv);
        if (argc < 0)
            fprintf(STDERR, "invalid arguments\n");
        else if (argc == 1 && !strncmp(argv[0], "exit", 5))
            break;
        else if (argc && builtin(argc, argv) < 0)
            failed(argv[0]);
#endif
    }
    fprintf(STDOUT, "shell exited\n");
    sys_exit(0);
}
