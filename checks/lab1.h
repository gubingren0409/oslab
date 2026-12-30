/* Test-only code, included in a disposable copy of main.c. */
static spinlock_t sum_lock;
static unsigned ready, done, unlocked, locked;

static void parallel(int cpu)
{
    if (cpu == 0) {
        spinlock_init(&sum_lock, "sum");
        printf("FORMAT %d %p %x %c %s %%\n", (-2147483647 - 1), 42U,
               (uint64)0x1234, 'Z', "ok");
    }
    __atomic_add_fetch(&ready, 1, __ATOMIC_SEQ_CST);
    while (__atomic_load_n(&ready, __ATOMIC_SEQ_CST) != 2)
        ;
    printf("Hello world from hart %d\n", cpu);
    for (int i = 0; i < 16; i++)
        printf("LINE %d:%d ABCDEFGHIJKLMNOPQRSTUVWXYZ\n", cpu, i);
    for (int i = 0; i < 1000000; i++) {
        /* Intentionally split the read and write. This is not an atomic increment. */
        unsigned old = __atomic_load_n(&unlocked, __ATOMIC_RELAXED);
        __atomic_store_n(&unlocked, old + 1, __ATOMIC_RELAXED);
    }
    for (int i = 0; i < 1000000; i++) {
        spinlock_acquire(&sum_lock);
        locked++;
        spinlock_release(&sum_lock);
    }
    if (__atomic_add_fetch(&done, 1, __ATOMIC_SEQ_CST) == 2) {
        printf("split=%d locked=%d\n", __atomic_load_n(&unlocked, __ATOMIC_RELAXED), locked);
        assert(locked == 2000000, "locked sum");
        printf("LAB1_LOCK_PASS\n");
    }
}
