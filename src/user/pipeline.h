#pragma once

/* builtin returns 1 for an external command, 0 on success and -1 on error. */
int builtin(int argc, char **argv);
void failed(char *name);
int shell_line(const char *line);
