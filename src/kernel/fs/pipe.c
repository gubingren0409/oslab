#ifdef OSLAB_PLUS
#include "mod.h"
#include "../proc/mod.h"

enum { CAPACITY = 512 };

struct pipe {
    spinlock_t lock;
    bool readers, writers;
    uint32 head, count;
    char data[CAPACITY];
};
_Static_assert(sizeof(struct pipe) <= PGSIZE, "pipe must fit one kernel page");

int pipe_alloc(file_t **reader, file_t **writer)
{
    file_t *r = file_alloc();
    if (!r)
        return -1;
    file_t *w = file_alloc();
    struct pipe *p = w ? pmem_alloc(true) : NULL;
    if (!p) {
        file_close(r);
        if (w)
            file_close(w);
        return -1;
    }
    spinlock_init(&p->lock, "pipe");
    p->readers = p->writers = true;
    r->pipe = w->pipe = p;
    r->readable = w->writbale = true;
    *reader = r;
    *writer = w;
    return 0;
}

// file_close calls this once per endpoint, after the last dup/fork alias.
void pipe_close(struct pipe *p, bool writer)
{
    spinlock_acquire(&p->lock);
    if (writer)
        p->writers = false;
    else
        p->readers = false;
    proc_wakeup(p);
    bool last = !p->readers && !p->writers;
    spinlock_release(&p->lock);
    if (last)
        pmem_free((uint64)p, true);
}

uint32 pipe_io(struct pipe *p, uint32 len, uint64 addr, bool write)
{
    pgtbl_t pt = myproc()->pgtbl;
    uint32 done = 0;
    spinlock_acquire(&p->lock);
    while (done < len) {
        if (write) {
            // A short write waits for its whole record, including a ring wrap.
            uint32 n = MIN(len - done, CAPACITY);
            while (p->readers && CAPACITY - p->count < n)
                proc_sleep(p, &p->lock);
            if (!p->readers)
                break;
            uint32 tail = (p->head + p->count) % CAPACITY;
            uint32 first = MIN(n, CAPACITY - tail);
            if (uvm_copyin(pt, (uint64)&p->data[tail], addr + done, first) < 0 ||
                uvm_copyin(pt, (uint64)p->data, addr + done + first, n - first) < 0)
                break;
            p->count += n;
            done += n;
        } else {
            while (!done && !p->count && p->writers)
                proc_sleep(p, &p->lock);
            if (!p->count)
                break;
            uint32 n = MIN(len - done, p->count);
            n = MIN(n, CAPACITY - p->head);
            n = MIN(n, PGSIZE - (addr + done) % PGSIZE);
            if (uvm_copyout(pt, addr + done, (uint64)&p->data[p->head], n) < 0)
                break;
            p->head = (p->head + n) % CAPACITY;
            p->count -= n;
            done += n;
        }
        proc_wakeup(p);
    }
    spinlock_release(&p->lock);
    return done;
}
#endif
