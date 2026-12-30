#include "mod.h"
#include "initcode.h"
#include "../fs/mod.h"

extern char trampoline[];
extern void swtch(context_t *old, context_t *new);
extern void trap_user_return(void);

static proc_t proc_list[N_PROC];
static proc_t *proczero;
static int global_pid;
static spinlock_t pid_lk, wait_lk;

void proc_init(void)
{
    spinlock_init(&pid_lk, "pid");
    spinlock_init(&wait_lk, "wait");
    global_pid = 1;
#ifdef OSLAB_MLFQ
    mlfq_init();
#endif
    for (int i = 0; i < N_PROC; i++)
    {
        spinlock_init(&proc_list[i].lk, "process");
        proc_list[i].state = UNUSED;
        proc_list[i].kstack = KSTACK(i);
    }
}

pgtbl_t proc_pgtbl_init(uint64 trapframe)
{
    if (trapframe == 0 || trapframe % PGSIZE || check_inkernel(trapframe))
        return NULL;
    pgtbl_t table = pmem_alloc(true);
    if (table == NULL)
        return NULL;
    if (vm_mappages(table, TRAMPOLINE, (uint64)trampoline, PGSIZE, PTE_R | PTE_X) < 0 ||
        vm_mappages(table, TRAPFRAME, trapframe, PGSIZE, PTE_R | PTE_W) < 0)
    {
        vm_freewalk(table);
        return NULL;
    }
    return table;
}

void proc_return(void)
{
    proc_t *p = myproc();
    assert(p && spinlock_holding(&p->lk), "proc_return: no handoff lock");
    spinlock_release(&p->lk);
    if (p == proczero) {
        fs_init();
        if (fs_ready()) {
            p->cwd=inode_get(ROOT_INODE);
            p->open_file[0]=file_open("/dev/stdin",FILE_OPEN_READ);
            p->open_file[1]=file_open("/dev/stdout",FILE_OPEN_WRITE);
            p->open_file[2]=file_open("/dev/stderr",FILE_OPEN_WRITE);
            assert(p->cwd && p->open_file[0] && p->open_file[1] && p->open_file[2],"init: stdio/cwd");
        }
    }
    trap_user_return();
    panic("proc_return: returned");
}

void proc_free(proc_t *p)
{
    assert(spinlock_holding(&p->lk) && p->state != RUNNING, "proc_free: unsafe state");
    assert(p->cwd==NULL,"proc_free: cwd must be closed before wait locks");
    for (int i=0;i<N_OPEN_FILE_PER_PROC;i++)
        assert(p->open_file[i]==NULL,"proc_free: live file");
    uvm_destroy_pgtbl(p->pgtbl);
    if (p->tf != NULL)
        pmem_free((uint64)p->tf, false);
    while (p->mmap)
    {
        mmap_region_t *next = p->mmap->next;
        mmap_region_free(p->mmap);
        p->mmap = next;
    }
    p->pgtbl = NULL;
    p->tf = NULL;
    p->pid = 0;
    p->parent = NULL;
    p->heap_top = 0;
    p->heap_base = 0;
    p->cwd = NULL;
    memset(p->open_file,0,sizeof(p->open_file));
    p->ustack_npage = 0;
    p->sleep_space = NULL;
    p->exit_code = 0;
    memset(p->name, 0, sizeof(p->name));
#ifdef OSLAB_PLUS
    p->kentry = NULL;
    p->karg = NULL;
#endif
    memset(&p->ctx, 0, sizeof(p->ctx));
    p->state = UNUSED;
}

static proc_t *alloc_slot(void)
{
    for (int i = 0; i < N_PROC; i++)
    {
        proc_t *p = &proc_list[i];
        spinlock_acquire(&p->lk);
        if (p->state != UNUSED)
        {
            spinlock_release(&p->lk);
            continue;
        }
        p->state = EMBRYO;
#ifdef OSLAB_PLUS
        p->sched = (struct sched_info){ .remaining = 1 };
#endif
        spinlock_acquire(&pid_lk);
        if (global_pid == 0x7fffffff)
        {
            spinlock_release(&pid_lk);
            p->state = UNUSED;
            spinlock_release(&p->lk);
            return NULL;
        }
        p->pid = global_pid++;
        spinlock_release(&pid_lk);
        p->ctx.sp = p->kstack + PGSIZE;
        return p;
    }
    return NULL;
}

proc_t *proc_alloc(void)
{
    proc_t *p = alloc_slot();
    if (!p)
        return NULL;
    p->tf = pmem_alloc(false);
    if (p->tf)
        p->pgtbl = proc_pgtbl_init((uint64)p->tf);
    if (!p->tf || !p->pgtbl) {
        proc_free(p);
        spinlock_release(&p->lk);
        return NULL;
    }
    p->ctx.ra = (uint64)proc_return;
    memmove(p->name, "process", 8);
    return p;
}

static void make_ready(proc_t *p)
{
#ifdef OSLAB_MLFQ
    // Only a real blocking sleep earns a promotion. A yield keeps its budget.
    if (p->state == SLEEPING && p->sched.level) {
        p->sched.level--;
        p->sched.remaining = 1u << p->sched.level;
        p->sched.promotions++;
    }
#endif
    p->state = RUNNABLE;
#ifdef OSLAB_MLFQ
    mlfq_enqueue(p);
#endif
}

void proc_make_first(void)
{
    assert(mycpuid() == boot_hartid && proczero == NULL, "proc_make_first: duplicate");
    assert(initcode_bin_len > 0 && initcode_bin_len <= PGSIZE, "proc_make_first: image size");
    proc_t *p = proc_alloc();
    if (p == NULL)
        panic("proc_make_first: out of memory");
    if (vm_user_alloc(p->pgtbl, USER_BASE, USER_BASE + PGSIZE, PTE_R | PTE_X | PTE_U) < 0 ||
        vm_user_alloc(p->pgtbl, USER_STACK_TOP - PGSIZE, USER_STACK_TOP, PTE_R | PTE_W | PTE_U) < 0)
    {
        proc_free(p);
        spinlock_release(&p->lk);
        panic("proc_make_first: mapping failed");
    }
    pte_t *code = vm_getpte(p->pgtbl, USER_BASE, false);
    memmove((void *)PTE_TO_PA(*code), initcode_bin, initcode_bin_len);
    asm volatile("fence.i" ::: "memory");
    p->heap_top = USER_HEAP_BASE;
    p->heap_base = USER_HEAP_BASE;
    p->ustack_npage = 1;
    p->tf->user_to_kern_epc = USER_BASE;
    p->tf->sp = USER_STACK_TOP;
    memmove(p->name, "proczero", 9);
    proczero = p;
    make_ready(p);
    spinlock_release(&p->lk);
}

static int publish(proc_t *child, proc_t *parent)
{
    int pid = child->pid;
    // EMBRYO cannot run. Reacquire in wait_lk -> process order.
    spinlock_release(&child->lk);
    spinlock_acquire(&wait_lk);
    spinlock_acquire(&child->lk);
    child->parent = parent;
    make_ready(child);
    spinlock_release(&child->lk);
    spinlock_release(&wait_lk);
    return pid;
}

#ifdef OSLAB_PLUS
static void kthread_entry(void)
{
    proc_t *p = myproc();
    assert(p->kentry && !p->pgtbl && !p->tf, "kthread: user context");
    spinlock_release(&p->lk);
    intr_on();
    p->kentry(p->karg);
    proc_exit(0);
}

// Only kernel code supplies an entry point. The caller owns arg until join.
int kthread_start(const char *name, void (*entry)(void *), void *arg)
{
    proc_t *p = alloc_slot();
    if (!p)
        return -1;
    p->ctx.ra = (uint64)kthread_entry;
    p->kentry = entry;
    p->karg = arg;
    memmove(p->name, name, MIN(strlen(name), sizeof(p->name)-1));
    return publish(p, myproc());
}
#endif

int proc_fork(void)
{
    proc_t *parent = myproc();
    proc_t *child = proc_alloc();
    if (child == NULL)
        return -1;
    mmap_region_t **link = &child->mmap;
    for (mmap_region_t *r = parent->mmap; r != NULL; r = r->next)
    {
        mmap_region_t *node = mmap_region_alloc();
        if (node == NULL)
            goto fail;
        *node = *r;
        node->next = NULL;
        *link = node;
        link = &node->next;
    }
    // Copy metadata first. Building the address space is the last fallible step.
#ifdef OSLAB_COW
    if (vm_fork_share(parent->pgtbl, child->pgtbl) < 0)
#else
    if (uvm_copy_pgtbl(parent->pgtbl, child->pgtbl, parent->heap_top,
                       parent->ustack_npage, parent->mmap) < 0)
#endif
        goto fail;
#ifdef OSLAB_PLUS
    // Metadata was borrowed while clone could still fail. Commit references
    // only now: a failed EMBRYO never needs an inode_put under its spinlock.
    for (mmap_region_t *r = child->mmap; r; r = r->next)
        if (r->file)
            inode_dup(r->file);
#endif
    child->heap_top = parent->heap_top;
    child->heap_base = parent->heap_base;
    child->cwd = parent->cwd ? inode_dup(parent->cwd) : NULL;
    for (int i=0;i<N_OPEN_FILE_PER_PROC;i++)
        child->open_file[i] = parent->open_file[i] ? file_dup(parent->open_file[i]) : NULL;
    child->ustack_npage = parent->ustack_npage;
    *child->tf = *parent->tf;
    child->tf->a0 = 0;
    memmove(child->name, parent->name, sizeof(child->name));
    return publish(child, parent);
fail:
    proc_free(child);
    spinlock_release(&child->lk);
    return -1;
}

void proc_sched(void)
{
    proc_t *p = myproc();
    cpu_t *c = mycpu();
    assert(p && spinlock_holding(&p->lk), "proc_sched: process lock");
    assert(c->noff == 1 && !intr_get() && p->state != RUNNING,
           "proc_sched: unsafe interrupt/state");
    int enabled = c->intena;
    swtch(&p->ctx, &c->ctx);
    // 进程可能在另一 hart 上恢复，不得继续写先前缓存的 CPU 对象。
    mycpu()->intena = enabled;
}

static void reschedule(bool tick)
{
    proc_t *p = myproc();
    if (p == NULL)
        return;
    spinlock_acquire(&p->lk);
#ifdef OSLAB_PLUS
    if (tick) {
        p->sched.ticks++;
        p->sched.charged[p->sched.level]++;
#ifdef OSLAB_MLFQ
        if (!mlfq_expired(p)) {
            spinlock_release(&p->lk);
            return;
        }
#endif
    }
#endif
    make_ready(p);
    proc_sched();
    spinlock_release(&p->lk);
}

void proc_tick(void)  { reschedule(true); }
void proc_yield(void) { reschedule(false); }

static void dispatch(cpu_t *c, proc_t *p)
{
#ifdef OSLAB_PLUS
    p->sched.dispatches++;
#endif
    p->state = RUNNING;
    c->proc = p;
    swtch(&c->ctx, &p->ctx);
    c->proc = NULL;
}

void proc_scheduler(void)
{
    cpu_t *c = mycpu();
    c->proc = NULL;
    while (1)
    {
        intr_on();
        // Drain pending interrupts, then keep SIE clear through the idle scan.
        // WFI wakes for locally enabled pending interrupts even with SIE=0;
        // the next loop enables delivery. This closes scan -> WFI lost wakeups.
        intr_off();
#ifdef OSLAB_MLFQ
        proc_t *p = mlfq_pick();
        if (p) {
            dispatch(c, p);
            spinlock_release(&p->lk);
            continue;
        }
#else
        bool found = false;
        for (int i = 0; i < N_PROC; i++)
        {
            proc_t *p = &proc_list[i];
            spinlock_acquire(&p->lk);
            if (p->state == RUNNABLE)
            {
                found = true;
                dispatch(c, p);
            }
            spinlock_release(&p->lk);
        }
        if (found)
            continue;
#endif
        asm volatile("wfi");
    }
}

#ifdef OSLAB_PLUS
// A snapshot covers one process, never the entire table. Do not hold a
// process lock while copying a result into a possibly COW user page.
int proc_snapshot(int index, uint64 addr)
{
    proc_t *self = myproc();
    for (int i = index; i < N_PROC; ++i) {
        proc_t *p = i == -1 ? self : &proc_list[i];
        spinlock_acquire(&p->lk);
        if (p->state == UNUSED || p->state == EMBRYO) {
            spinlock_release(&p->lk);
            continue;
        }
        struct proc_info out = { .pid = p->pid, .state = p->state, .sched = p->sched };
        memmove(out.name, p->name, sizeof(out.name));
        spinlock_release(&p->lk);
        if (uvm_copyout(self->pgtbl, addr, (uint64)&out, sizeof(out)) < 0)
            return -1;
        return i == -1 ? 1 : i + 1;
    }
    return 0;
}
#endif

void proc_sleep(void *channel, spinlock_t *lock)
{
    proc_t *p = myproc();
    assert(p && lock != &p->lk && spinlock_holding(lock), "proc_sleep: invalid condition lock");
    spinlock_acquire(&p->lk);
    spinlock_release(lock);
    p->sleep_space = channel;
    p->state = SLEEPING;
    proc_sched();
    p->sleep_space = NULL;
    spinlock_release(&p->lk);
    spinlock_acquire(lock);
}

void proc_wakeup(void *channel)
{
    proc_t *current = myproc();
    for (int i = 0; i < N_PROC; i++)
    {
        proc_t *p = &proc_list[i];
        if (p == current)
            continue;
        spinlock_acquire(&p->lk);
        if (p->state == SLEEPING && p->sleep_space == channel)
            make_ready(p);
        spinlock_release(&p->lk);
    }
}

static void proc_try_wakeup(proc_t *p)
{
    if (p == NULL || p == myproc())
        return;
    spinlock_acquire(&p->lk);
    if (p->state == SLEEPING && p->sleep_space == p)
        make_ready(p);
    spinlock_release(&p->lk);
}

static void proc_reparent(proc_t *parent)
{
    for (int i = 0; i < N_PROC; i++)
        if (proc_list[i].parent == parent)
            proc_list[i].parent = proczero;
    proc_try_wakeup(proczero);
}

void proc_exit(int status)
{
    proc_t *p = myproc();
    for (int i=0;i<N_OPEN_FILE_PER_PROC;i++) if (p->open_file[i]) {
        file_close(p->open_file[i]); p->open_file[i]=NULL;
    }
#ifdef OSLAB_PLUS
    uvm_put_files(p->mmap);
#endif
    inode_put(p->cwd); p->cwd=NULL;
    spinlock_acquire(&wait_lk);
    proc_reparent(p);
    proc_try_wakeup(p->parent);
    spinlock_acquire(&p->lk);
    p->exit_code = status;
    p->state = ZOMBIE;
    spinlock_release(&wait_lk);
    proc_sched();
    panic("proc_exit: resumed");
}

static int wait_child(uint64 user_addr, int target)
{
    proc_t *parent = myproc();
    spinlock_acquire(&wait_lk);
    while (1)
    {
        bool have_child = false;
        for (int i = 0; i < N_PROC; i++)
        {
            proc_t *p = &proc_list[i];
            if (p == proczero || p->parent != parent)
                continue;
            spinlock_acquire(&p->lk);
#ifdef OSLAB_PLUS
            if (target ? p->pid != target || !p->kentry : p->kentry != NULL) {
                spinlock_release(&p->lk);
                continue;
            }
#endif
            have_child = true;
            if (p->state == ZOMBIE)
            {
                if (user_addr && uvm_copyout(parent->pgtbl, user_addr,
                                             (uint64)&p->exit_code, sizeof(p->exit_code)) < 0)
                {
                    spinlock_release(&p->lk);
                    spinlock_release(&wait_lk);
                    return -1;
                }
                int pid = p->pid;
                proc_free(p);
                spinlock_release(&p->lk);
                spinlock_release(&wait_lk);
                return pid;
            }
            spinlock_release(&p->lk);
        }
        if (!have_child)
        {
            spinlock_release(&wait_lk);
            return -1;
        }
        proc_sleep(parent, &wait_lk);
    }
}

int proc_wait(uint64 user_addr)
{
    return wait_child(user_addr, 0);
}

#ifdef OSLAB_PLUS
void kthread_join(int pid)
{
    int reaped = wait_child(0, pid);
    assert(reaped == pid, "kthread: lost child");
}
#endif
