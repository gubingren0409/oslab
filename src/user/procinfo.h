#pragma once

/* Exported by SYS_ps. No kernel pointers, all integer fields are 32-bit. */
struct sched_info {
    unsigned level, remaining;
    unsigned ticks, dispatches, demotions, promotions, boosts, preemptions;
    unsigned charged[3];
};

struct proc_info {
    int pid, state;
    char name[16];
    struct sched_info sched;
};
