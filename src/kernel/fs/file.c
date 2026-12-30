#include "mod.h"
#include "../proc/mod.h"
static file_t table[N_FILE];
static spinlock_t table_lock;
void file_init(void)
{
    spinlock_init(&table_lock,"file table");
    for (int i=0;i<N_FILE;i++) sleeplock_init(&table[i].io_lock,"file offset");
}
file_t *file_alloc(void)
{
    spinlock_acquire(&table_lock);
    for (int i=0;i<N_FILE;i++) if (!table[i].ref) {
        table[i].ref=1; table[i].ip=NULL; table[i].offset=0;
        table[i].readable=table[i].writbale=false;
#ifdef OSLAB_PLUS
        table[i].pipe = NULL;
        table[i].append = false;
#endif
        spinlock_release(&table_lock); return &table[i];
    }
    spinlock_release(&table_lock); return NULL;
}
file_t *file_dup(file_t *f)
{
    spinlock_acquire(&table_lock);
    assert(f && f->ref,"file_dup: ref"); f->ref++;
    spinlock_release(&table_lock); return f;
}
void file_close(file_t *f)
{
    spinlock_acquire(&table_lock);
    assert(f && f->ref,"file_close: ref");
    if (--f->ref) {
        spinlock_release(&table_lock);
        return;
    }
    // The table slot may be reused as soon as table_lock is released.
    inode_t *ip = f->ip;
#ifdef OSLAB_PLUS
    struct pipe *p = f->pipe;
    bool writer = f->writbale;
#endif
    spinlock_release(&table_lock);
#ifdef OSLAB_PLUS
    if (p)
        pipe_close(p, writer);
#endif
    inode_put(ip);
}
file_t *file_open(char *path, uint32 mode)
{
    if (!(mode&(FILE_OPEN_READ|FILE_OPEN_WRITE)) || (mode&~FILE_OPEN_MASK)) return NULL;
#ifdef OSLAB_PLUS
    bool modify = mode & (FILE_OPEN_TRUNC | FILE_OPEN_APPEND);
    if (modify && !(mode & FILE_OPEN_WRITE)) return NULL;
#endif
    file_t *f=file_alloc();
    if (!f) return NULL;
    inode_t *ip=path_to_inode(path);
    if (!ip && (mode&FILE_OPEN_CREATE)) ip=path_create_inode(path,INODE_TYPE_DATA,1,1);
    if (!ip) { file_close(f); return NULL; }
    inode_lock(ip);
    bool ok=ip->disk_info.type==INODE_TYPE_DATA ||
        (ip->disk_info.type==INODE_TYPE_DIR && !(mode&FILE_OPEN_WRITE)) ||
        (ip->disk_info.type==INODE_TYPE_DIVICE && device_open_check(ip->disk_info.major,mode));
#ifdef OSLAB_PLUS
    if (vfs_readonly(ip->inode_num) && (mode & (FILE_OPEN_WRITE | FILE_OPEN_CREATE)))
        ok = false;
    if (modify && ip->disk_info.type != INODE_TYPE_DATA)
        ok = false;
    if (ok && (mode & FILE_OPEN_TRUNC))
        inode_truncate(ip);
    f->append = (mode & FILE_OPEN_APPEND) != 0;
#endif
    inode_unlock(ip);
    if (!ok) { inode_put(ip); file_close(f); return NULL; }
    f->ip=ip; f->readable=(mode&FILE_OPEN_READ)!=0; f->writbale=(mode&FILE_OPEN_WRITE)!=0;
    return f;
}
static uint32 file_io(file_t *f, uint32 len, uint64 addr, bool user, bool write)
{
    if (!f || (write ? !f->writbale : !f->readable)) return -1;
#ifdef OSLAB_PLUS
    if (f->pipe)
        return user ? pipe_io(f->pipe, len, addr, write) : (uint32)-1;
#endif
    if (!f->ip) return -1;
    sleeplock_acquire(&f->io_lock);
    inode_t *ip=f->ip; inode_lock(ip);
    uint32 result=(uint32)-1;
    switch (ip->disk_info.type) {
    case INODE_TYPE_DATA:
#ifdef OSLAB_PLUS
        // Choose EOF while holding the inode lock across the entire write.
        if (write && f->append)
            f->offset = ip->disk_info.size;
#endif
        result=write ? inode_write_data(ip,f->offset,len,(void *)addr,user) :
                       inode_read_data(ip,f->offset,len,(void *)addr,user);
        if (result!=(uint32)-1) f->offset+=result;
        break;
    case INODE_TYPE_DIR:
        if (!write) result=dentry_transmit(ip,addr,len,user);
        break;
    case INODE_TYPE_DIVICE:
        result=write ? device_write_data(ip->disk_info.major,len,addr,user) :
                       device_read_data(ip->disk_info.major,len,addr,user);
        break;
    }
    inode_unlock(ip); sleeplock_release(&f->io_lock);
    return result;
}
uint32 file_read(file_t *f,uint32 len,uint64 dst,bool user) { return file_io(f,len,dst,user,false); }
uint32 file_write(file_t *f,uint32 len,uint64 src,bool user) { return file_io(f,len,src,user,true); }
uint32 file_lseek(file_t *f,uint32 offset,uint32 flag)
{
    if (!f || !f->ip || flag>FILE_LSEEK_SUB) return -1;
    sleeplock_acquire(&f->io_lock); inode_lock(f->ip);
    uint32 result=(uint32)-1;
    if (f->ip->disk_info.type==INODE_TYPE_DATA) {
        uint64 next=flag==FILE_LSEEK_SET ? offset : flag==FILE_LSEEK_ADD ?
            (uint64)f->offset+offset : offset>f->offset ? 0 : f->offset-offset;
        if (next>f->ip->disk_info.size) next=f->ip->disk_info.size;
        result=f->offset=next;
    }
    inode_unlock(f->ip); sleeplock_release(&f->io_lock);
    return result;
}
uint32 file_get_stat(file_t *f,uint64 dst)
{
    if (!f || !f->ip) return -1;
    sleeplock_acquire(&f->io_lock); inode_lock(f->ip);
    file_stat_t stat={.type=f->ip->disk_info.type,.nlink=f->ip->disk_info.nlink,
        .size=f->ip->disk_info.size,.inode_num=f->ip->inode_num,.offset=f->offset};
    int result=uvm_copyout(myproc()->pgtbl,dst,(uint64)&stat,sizeof(stat));
    inode_unlock(f->ip); sleeplock_release(&f->io_lock);
    return result;
}
