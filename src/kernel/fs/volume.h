#pragma once

// A read-only filesystem supplies a stable directory index and read extents.
// The rest of the kernel only deals in normal inode and file operations.
enum { VOLUME_NODES = 64 };
struct volume_node {
    char name[60];
    unsigned parent, size, cookie;
    int directory;
};

struct volume {
    unsigned count;
    struct volume_node nodes[VOLUME_NODES];
    const unsigned char *(*extent)(const struct volume_node *, unsigned offset,
                                    unsigned *length);
};

int fat12_mount(struct volume *v, const unsigned char *bytes, unsigned length);
