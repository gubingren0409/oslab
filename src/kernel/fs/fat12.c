#ifdef OSLAB_FAT
#include "volume.h"

// One immutable FAT12 device. Validate all reachable chains before publication.
// Only the cluster numbers are indexed. File contents stay in the image.
typedef unsigned char byte;
enum { SECTOR = 512, MAX_CLUSTERS = 4084 };
static const byte *table, *data;
static unsigned cluster_bytes, cluster_count;
static unsigned short extents[MAX_CLUSTERS];

static unsigned le16(const byte *p)
{
    return p[0] | ((unsigned)p[1] << 8);
}

static unsigned le32(const byte *p)
{
    return le16(p) | (le16(p+2) << 16);
}

static unsigned next_cluster(unsigned c)
{
    unsigned pair = le16(table + c + c/2);
    return c & 1 ? pair >> 4 : pair & 0xfff;
}

static const byte *block(unsigned cluster)
{
    return data + (cluster-2)*cluster_bytes;
}

static const byte *span(const struct volume_node *node, unsigned off, unsigned *len)
{
    unsigned pos = off % cluster_bytes;
    if (*len > cluster_bytes-pos)
        *len = cluster_bytes-pos;
    return block(extents[node->cookie + off/cluster_bytes]) + pos;
}

static int parse_name(char *dst, const byte *entry)
{
    int n = 0;
    for (int i = 0; i < 11; i++) {
        byte ch = entry[i];
        if (ch == ' ')
            continue;
        if ((i && i != 8 && entry[i-1] == ' ') || (i == 8 && !n))
            return -1;
        if (ch < 0x21 || ch > 0x7e || ch == '/' || ch == '\\' || ch == '.')
            return -1;
        if (i == 8 && n)
            dst[n++] = '.';
        dst[n++] = ch >= 'a' && ch <= 'z' ? ch - 'a' + 'A' : ch;
    }
    dst[n] = 0;
    return n ? 0 : -1;
}

static int directory(struct volume *v, unsigned parent, const byte *p, unsigned bytes)
{
    for (unsigned i = 0; i < bytes; i += 32, p += 32) {
        if (!p[0])
            return 1;
        // Deleted, volume-label and LFN entries. The VFS supplies . and ..
        if (p[0] == 0xe5 || (p[11] & 8) || p[0] == '.')
            continue;
        if (v->count == VOLUME_NODES || le16(p+20))
            return -1;
        struct volume_node *n = &v->nodes[v->count++];
        if (parse_name(n->name, p) < 0)
            return -1;
        for (unsigned j = 1; j+1 < v->count; j++) {
            const struct volume_node *other = &v->nodes[j];
            if (other->parent != parent)
                continue;
            unsigned k = 0;
            while (n->name[k] && n->name[k] == other->name[k])
                k++;
            if (n->name[k] == other->name[k])
                return -1;
        }
        n->parent = parent;
        n->directory = (p[11] & 0x10) != 0;
        n->cookie = le16(p+26);
        n->size = le32(p+28);
        if (n->directory && n->size)
            return -1;
    }
    return 0;
}

int fat12_mount(struct volume *v, const byte *b, unsigned length)
{
    if (length < SECTOR || le16(b+510) != 0xaa55 || le16(b+11) != SECTOR)
        return -1;
    unsigned spc = b[13], reserved = le16(b+14), fats = b[16];
    unsigned entries = le16(b+17), per_fat = le16(b+22);
    unsigned sectors = le16(b+19) ? le16(b+19) : le32(b+32);
    unsigned root = reserved + fats*per_fat;
    unsigned first = root + (entries*32 + SECTOR-1)/SECTOR;
    if (!reserved || !per_fat || !entries || !spc || spc > 128 || (spc & (spc-1)) ||
        (fats != 1 && fats != 2) || sectors > length/SECTOR || sectors <= first)
        return -1;
    cluster_count = (sectors-first)/spc;
    if (!cluster_count || cluster_count > MAX_CLUSTERS ||
        ((cluster_count+2)*3+1)/2 > per_fat*SECTOR)
        return -1;
    cluster_bytes = spc * SECTOR;
    table = b + reserved*SECTOR;
    data = b + first*SECTOR;
    if (fats == 2)
        for (unsigned i = 0; i < per_fat*SECTOR; i++)
            if (table[i] != table[i+per_fat*SECTOR])
                return -1;
    if (table[0] != b[21] || table[1] != 0xff || table[2] != 0xff)
        return -1;

    v->count = 1;
    v->nodes[0] = (struct volume_node){.directory=1};
    if (directory(v, 0, b + root*SECTOR, entries*32) < 0)
        return -1;
    byte used[(MAX_CLUSTERS+7)/8] = {0};
    unsigned end = 0;
    // Breadth first: subdirectories append nodes to the same bounded array.
    for (unsigned i = 1; i < v->count; i++) {
        struct volume_node *n = &v->nodes[i];
        unsigned c = n->cookie;
        if (!n->directory && !n->size) {
            if (c)
                return -1;
            continue;
        }
        n->cookie = end;
        int finished = 0;
        do {
            if (c < 2 || c >= 0xff0 || c-2 >= cluster_count)
                return -1;
            unsigned bit = c-2;
            if (used[bit/8] & (1u << (bit%8)))
                return -1;  // cycle or cross-linked data
            used[bit/8] |= 1u << (bit%8);
            if (n->directory) {
                if (!finished)
                    finished = directory(v, i, block(c), cluster_bytes);
                if (finished < 0)
                    return -1;
            } else {
                extents[end++] = c;
            }
            c = next_cluster(c);
        } while (c < 0xff8);
        if (!n->directory && (n->size-1)/cluster_bytes + 1 != end - n->cookie)
            return -1;
    }
    v->extent = span;
    return 0;
}
#endif
