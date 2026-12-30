#include "help.h"
#include "pipeline.h"

// Ten descriptors per process. The shell reserves 0..2, then up to three pairs.
enum { STAGES = 4 };
struct command {
    char *argv[ELF_MAXARGS+1], *input, *output;
    int argc;
    bool append;
};

static bool special(char c)
{
    return c == '|' || c == '<' || c == '>';
}

// Parse the whole line before opening a file. Decoding a quoted word removes
// its quotes and consumes at most one separator byte for its terminating NUL.
static int parse(const char *s, struct command *cmd, char *out)
{
    int stage = 0;
    char **path = NULL;
    while (*s) {
        if (*s == ' ' || *s == '\t') {
            s++;
            continue;
        }
        struct command *c = &cmd[stage];
        if (special(*s)) {
            if (path)
                return -1;
            char op = *s++;
            if (op == '|') {
                if (!c->argc || c->output || stage + 1 == STAGES)
                    return -1;
                stage++;
            } else if (op == '<') {
                if (stage || c->input)
                    return -1;
                path = &c->input;
            } else {
                if (c->output)
                    return -1;
                if (*s == '>') {
                    c->append = true;
                    s++;
                }
                path = &c->output;
            }
            continue;
        }
        char *word = out;
        while (*s && *s != ' ' && *s != '\t' && !special(*s)) {
            if (*s == '"' || *s == '\'') {
                char quote = *s++;
                while (*s && *s != quote)
                    *out++ = *s++;
                if (!*s)
                    return -1;
                s++;
            } else {
                *out++ = *s++;
            }
        }
        *out++ = 0;
        if (path) {
            if (!word[0])
                return -1;
            *path = word;
            path = NULL;
        } else {
            if (c->argc == ELF_MAXARGS || (!c->argc && !word[0]))
                return -1;
            c->argv[c->argc++] = word;
        }
    }
    if (path || (!cmd[stage].argc && (stage || cmd[stage].input || cmd[stage].output)))
        return -1;
    return cmd[stage].argc ? stage + 1 : 0;
}

static int redirect(char *path, int to, int mode)
{
    int fd = sys_open(path, mode);
    if (fd < 0)
        return -1;
    int rc = sys_dup2(fd, to);
    if (fd != to)
        sys_close(fd);
    return rc;
}

static void close_pairs(int pipes[][2], int count)
{
    for (int j = 0; j < count; ++j) {
        sys_close(pipes[j][0]);
        sys_close(pipes[j][1]);
    }
}

static void stage_run(struct command *c, int i, int n, int pipes[][2], bool simple)
{
    if ((i && sys_dup2(pipes[i-1][0], STDIN) < 0) ||
        (i+1 < n && sys_dup2(pipes[i][1], STDOUT) < 0))
        sys_exit(126);
    close_pairs(pipes, n-1);
    int mode = OPEN_CREATE | OPEN_WRITE | (c->append ? OPEN_APPEND : OPEN_TRUNC);
    if ((c->input && redirect(c->input, STDIN, OPEN_READ) < 0) ||
        (c->output && redirect(c->output, STDOUT, mode) < 0)) {
        failed("redirect");
        sys_exit(126);
    }
    if (!simple) {
        int rc = builtin(c->argc, c->argv);
        if (rc < 0)
            failed(c->argv[0]);
        if (rc <= 0)
            sys_exit(rc < 0);
    }
    char *name = c->argv[0];
    sys_exec(name, c->argv);
    // Tools in / remain accessible after cd. Explicit paths are never retried.
    int j = 0;
    while (name[j] && name[j] != '/')
        j++;
    if (!name[j] && j < MAXLEN_STR) {
        char path[MAXLEN_STR+1] = "/";
        memmove(path+1, name, j+1);
        sys_exec(path, c->argv);
    }
    failed(name);
    sys_exit(127);
}

int shell_line(const char *line)
{
    struct command cmds[STAGES] = {0};
    char words[MAXLEN_STR+1];
    int pipes[STAGES-1][2];
    int n = parse(line, cmds, words);
    if (n <= 0) {
        if (n < 0)
            fprintf(STDERR, "invalid arguments\n");
        return 0;
    }
    struct command *c = cmds;
    bool simple = n == 1 && !c->input && !c->output;
    if (simple) {
        if (c->argc == 1 && !strncmp(c->argv[0], "exit", 5))
            return 1;
        int rc = builtin(c->argc, c->argv);
        if (rc < 0)
            failed(c->argv[0]);
        if (rc <= 0)
            return 0;
    }
    for (int i = 0; i < n-1; i++) {
        if (sys_pipe(pipes[i]) < 0) {
            close_pairs(pipes, i);
            failed("pipe");
            return 0;
        }
    }
    int launched = 0;
    while (launched < n) {
        int pid = sys_fork();
        if (pid < 0) {
            failed("fork");
            break;
        }
        if (!pid)
            stage_run(&cmds[launched], launched, n, pipes, simple);
        launched++;
    }
    // All readers and writers are running. Drop every parent alias before wait.
    close_pairs(pipes, n-1);
    int last_error = 0;
    while (launched--) {
        uint32 status;
        if ((int)sys_wait(&status) < 0) {
            failed("wait");
            break;
        }
        if (status)
            last_error = status;
    }
    if (simple || last_error)
        fprintf(STDOUT, "exit %d\n", last_error);
    return 0;
}
