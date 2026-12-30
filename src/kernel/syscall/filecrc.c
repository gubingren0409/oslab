#ifdef OSLAB_PLUS
#include "mod.h"
#include "../fs/mod.h"

struct crc_job {
    inode_t *ip;
    uint32 crc;
    bool done;
};

// A worker owns one scratch page and never accesses the caller's user memory.
// The inode lock gives a consistent per-file read without moving file->offset.
static void checksum(void *arg)
{
    struct crc_job *job = arg;
    uint8 *page = pmem_alloc(true);
    if (!page)
        return;
    inode_t *ip = job->ip;
    inode_lock(ip);
    if (ip->disk_info.type == INODE_TYPE_DATA) {
        uint32 crc = ~0u;
        uint32 pos = 0;
        while (pos < ip->disk_info.size) {
            uint32 n = MIN(PGSIZE, ip->disk_info.size - pos);
            if (inode_read_data(ip, pos, n, page, false) != n)
                break;
            for (uint32 i = 0; i < n; i++) {
                crc ^= page[i];
                for (int b = 0; b < 8; b++)
                    crc = (crc >> 1) ^ ((crc & 1) ? 0xedb88320u : 0);
            }
            pos += n;
        }
        job->crc = ~crc;
        job->done = pos == ip->disk_info.size;
    }
    inode_unlock(ip);
    pmem_free((uint64)page, true);
}

uint64 sys_filecrc(void)
{
    uint64 src = arg_raw(0), dst = arg_raw(1), count = arg_raw(2);
    int fd[CRC_MAX_FILES], pid[CRC_MAX_FILES];
    uint32 out[CRC_MAX_FILES];
    struct crc_job jobs[CRC_MAX_FILES] = {0};
    proc_t *p = myproc();
    if (!count || count > CRC_MAX_FILES ||
        !user_range(src, count * sizeof(int), PTE_R) ||
        !user_range(dst, count * sizeof(uint32), PTE_W) ||
        uvm_copyin(p->pgtbl, (uint64)fd, src, count * sizeof(int)) < 0)
        return -1;
    for (int i = 0; i < count; i++) {
        if (fd[i] < 0 || fd[i] >= N_OPEN_FILE_PER_PROC)
            return -1;
        file_t *f = p->open_file[fd[i]];
        if (!f || !f->readable || !f->ip)
            return -1;
        jobs[i].ip = f->ip;
    }
    // The caller cannot close these descriptors while in this syscall. Join
    // every started worker, including partial launch, before leaving its stack.
    int started = 0;
    while (started < count) {
        pid[started] = kthread_start("filecrc", checksum, &jobs[started]);
        if (pid[started] < 0)
            break;
        started++;
    }
    bool ok = started == count;
    for (int i = 0; i < started; i++) {
        kthread_join(pid[i]);
        ok = ok && jobs[i].done;
        out[i] = jobs[i].crc;
    }
    if (!ok)
        return -1;
    return uvm_copyout(p->pgtbl, dst, (uint64)out, count * sizeof(uint32));
}
#endif
