#ifdef OSLAB_FAT
#include "mod.h"
#include "../proc/mod.h"
#include "volume.h"

extern const uint8 fat_disk_begin[], fat_disk_end[];
static struct volume volume;
static uint32 mountpoint;  // 0 means native root, never used for mounting
#define VIRTUAL_BASE 0x80000000u

void vfs_init(void)
{
    // The native mkfs reserves an empty directory. Never mask existing content.
    inode_t *ip = path_to_inode("/fat");
    if (!ip)
        return;
    inode_lock(ip);
    uint32 num = ip->inode_num;
    bool empty = ip->disk_info.type == INODE_TYPE_DIR &&
                 ip->disk_info.size == 2*sizeof(dentry_t) &&
                 dentry_search(ip, ".") == num && dentry_search(ip, "..") == ROOT_INODE;
    inode_unlock(ip);
    inode_put(ip);
    if (!empty || fat12_mount(&volume, fat_disk_begin, fat_disk_end-fat_disk_begin)) {
        printf("VFS: FAT12 not mounted\n");
        return;
    }
    mountpoint = num;
    printf("VFS: /fat FAT12 read-only nodes=%d\n", volume.count);
}

bool vfs_readonly(uint32 num)
{
    return mountpoint && (num == mountpoint ||
           (num > VIRTUAL_BASE && num - VIRTUAL_BASE < volume.count));
}

static uint32 index_of(uint32 num)
{
    return num == mountpoint ? 0 : num - VIRTUAL_BASE;
}

static uint32 ino(unsigned index)
{
    return index ? VIRTUAL_BASE + index : mountpoint;
}

void vfs_load(inode_t *ip)
{
    unsigned id = index_of(ip->inode_num);
    struct volume_node *node = &volume.nodes[id];
    uint32 size = node->size;
    if (node->directory) {
        size = 2*sizeof(dentry_t);
        for (unsigned j = 1; j < volume.count; j++)
            if (volume.nodes[j].parent == id)
                size += sizeof(dentry_t);
    }
    ip->disk_info = (inode_disk_t){
        .type = node->directory ? INODE_TYPE_DIR : INODE_TYPE_DATA,
        .size = size, .nlink = 1
    };
}

// Reuse the regular inode cache, cwd, descriptor offsets, exec and mmap.
// The backend only locates the next physically contiguous byte range.
uint32 vfs_read(inode_t *ip, uint32 offset, uint32 len, void *dst, bool user)
{
    const struct volume_node *node = &volume.nodes[index_of(ip->inode_num)];
    if (node->directory)
        return -1;
    uint32 done = 0;
    while (done < len) {
        unsigned n = len-done;
        const uint8 *src = volume.extent(node, offset+done, &n);
        if (user) {
            if (uvm_copyout(myproc()->pgtbl, (uint64)dst+done, (uint64)src, n) < 0)
                return done ? done : (uint32)-1;
        } else {
            memmove((uint8 *)dst+done, src, n);
        }
        done += n;
    }
    return done;
}

uint32 vfs_lookup(inode_t *ip, char *name)
{
    unsigned id = index_of(ip->inode_num);
    if (!strncmp(name, ".", 2))
        return ip->inode_num;
    if (!strncmp(name, "..", 3))
        return id ? ino(volume.nodes[id].parent) : ROOT_INODE;
    char upper[MAXLEN_FILENAME];
    for (int i = 0; i < MAXLEN_FILENAME; i++) {
        char c = name[i];
        upper[i] = c >= 'a' && c <= 'z' ? c-'a'+'A' : c;
        if (!c)
            break;
    }
    for (unsigned i = 1; i < volume.count; i++)
        if (volume.nodes[i].parent == id && !strncmp(volume.nodes[i].name, upper, sizeof(upper)))
            return ino(i);
    return INVALID_INODE_NUM;
}

uint32 vfs_name(inode_t *parent, uint32 child, char *name)
{
    if (!vfs_readonly(child) || child == mountpoint)
        return -1;
    const struct volume_node *n = &volume.nodes[index_of(child)];
    if (ino(n->parent) != parent->inode_num)
        return -1;
    memmove(name, n->name, strlen(n->name)+1);
    return 0;
}

uint32 vfs_entries(inode_t *ip, uint64 dst, uint32 len, bool user)
{
    unsigned id = index_of(ip->inode_num);
    uint32 done = 0;
    for (int i = -1; i < (int)volume.count && len-done >= sizeof(dentry_t); i++) {
        dentry_t entry = {0};
        if (i < 0) {
            entry.name[0] = '.';
            entry.inode_num = ip->inode_num;
        } else if (!i) {
            entry.name[0] = entry.name[1] = '.';
            entry.inode_num = id ? ino(volume.nodes[id].parent) : ROOT_INODE;
        } else {
            const struct volume_node *n = &volume.nodes[i];
            if (n->parent != id)
                continue;
            memmove(entry.name, n->name, strlen(n->name)+1);
            entry.inode_num = ino(i);
        }
        if (user) {
            if (uvm_copyout(myproc()->pgtbl, dst+done, (uint64)&entry, sizeof(entry)) < 0)
                return done ? done : (uint32)-1;
        } else {
            memmove((void *)(dst+done), &entry, sizeof(entry));
        }
        done += sizeof(entry);
    }
    return done;
}
#endif
