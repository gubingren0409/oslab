#ifdef OSLAB_MLFQ
#include "mod.h"

// Three global FIFO queues. Enqueue under p->lk then ready_lock. Dequeue
// claims the entry under ready_lock and drops it before acquiring p->lk.
// Only the winning scheduler can take a RUNNABLE process out of that state.
enum { LEVELS = 3, AGE_TICKS = 12 };
static struct {
    proc_t *head, *tail;
} queues[LEVELS];
static spinlock_t ready_lock;

void mlfq_init(void)
{
    spinlock_init(&ready_lock, "ready");
}

static void set_level(struct sched_info *s, unsigned level)
{
    s->level = level;
    s->remaining = 1u << level;
}

void mlfq_enqueue(proc_t *p)
{
    struct sched_info *s = &p->sched;
    assert(spinlock_holding(&p->lk) && p->state == RUNNABLE, "enqueue: bad state");
    spinlock_acquire(&ready_lock);
    unsigned q = s->level;
    p->ready_next = NULL;
    p->ready_at = r_time();
    if (queues[q].tail)
        queues[q].tail->ready_next = p;
    else
        queues[q].head = p;
    queues[q].tail = p;
    spinlock_release(&ready_lock);
}

// FIFO order means the oldest runnable task must be at one of the heads.
// Sample time under the queue lock; timer_wait holds its own lock on wakeup.
static int oldest_due(void)
{
    uint64 now = r_time(), longest = 0;
    int due = -1;
    for (int i = 0; i < LEVELS; i++) {
        proc_t *head = queues[i].head;
        if (!head)
            continue;
        uint64 wait = now - head->ready_at;
        if (wait >= (uint64)AGE_TICKS * INTERVAL && wait > longest) {
            longest = wait;
            due = i;
        }
    }
    return due;
}

proc_t *mlfq_pick(void)
{
    spinlock_acquire(&ready_lock);
    int due = oldest_due();
    int q = due;
    if (q < 0)
        for (q = 0; q < LEVELS && !queues[q].head; q++)
            ;
    if (q == LEVELS) {
        spinlock_release(&ready_lock);
        return NULL;
    }
    proc_t *p = queues[q].head;
    queues[q].head = p->ready_next;
    if (!queues[q].head)
        queues[q].tail = NULL;
    p->ready_next = NULL;
    spinlock_release(&ready_lock);

    spinlock_acquire(&p->lk);
    assert(p->state == RUNNABLE && p->sched.level == q, "dequeue: bad state");
    if (due > 0) {
        set_level(&p->sched, 0);
        p->sched.boosts++;
    }
    return p;  // pass the process lock to the normal switch protocol
}

bool mlfq_expired(proc_t *p)
{
    struct sched_info *s = &p->sched;
    if (--s->remaining == 0) {
        if (s->level + 1 < LEVELS) {
            s->level++;
            s->demotions++;
        }
        set_level(s, s->level);
        return true;
    }
    // Higher-priority arrivals preempt at the next tick. Preserve unspent time.
    spinlock_acquire(&ready_lock);
    bool preempt = oldest_due() >= 0;
    for (unsigned q = 0; q < s->level; q++)
        if (queues[q].head)
            preempt = true;
    spinlock_release(&ready_lock);
    if (preempt)
        s->preemptions++;
    return preempt;
}
#endif
