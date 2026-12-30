/* Same parser as the kernel. Exit 1 is reserved for an unmountable volume. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "volume.h"

int main(int argc, char **argv)
{
    if (argc < 2)
        return 2;
    FILE *f = fopen(argv[1], "rb");
    if (!f || fseek(f, 0, SEEK_END))
        return 2;
    long len = ftell(f);
    rewind(f);
    unsigned char *p = malloc(len);
    if (!p || fread(p, 1, len, f) != (size_t)len)
        return 2;
    fclose(f);
    struct volume v;
    if (fat12_mount(&v, p, len)) {
        free(p);
        return 1;
    }
    unsigned id = 0;
    for (int i = 2; i < argc; i++) {
        unsigned j;
        for (j = 1; j < v.count; j++)
            if (v.nodes[j].parent == id && !strcmp(v.nodes[j].name, argv[i]))
                break;
        if (j == v.count)
            return 3;
        id = j;
    }
    struct volume_node *node = &v.nodes[id];
    if (node->directory)
        return 3;
    for (unsigned off = 0; off < node->size; ) {
        unsigned n = node->size-off;
        if (n > 521)
            n = 521;
        const unsigned char *bytes = v.extent(node, off, &n);
        if (!n || fwrite(bytes, 1, n, stdout) != n)
            return 4;
        off += n;
    }
    free(p);
    return 0;
}
