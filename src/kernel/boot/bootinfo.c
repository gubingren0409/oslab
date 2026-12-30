/* QEMU virt, flattened devicetree v17. The root and soc use 2+2 cells.
 * Read only the properties needed for the optional Lab1 comparison. */
#include "bootinfo.h"

BootInfo boot_info;

static uint32 be32(const uint8 *p)
{
    return (uint32)p[0] << 24 | (uint32)p[1] << 16 | (uint32)p[2] << 8 | p[3];
}

static uint64 be64(const uint8 *p)
{
    return (uint64)be32(p) << 32 | be32(p + 4);
}

static bool starts(const uint8 *s, uint32 size, const char *prefix)
{
    while (*prefix) {
        if (!size || *s++ != *prefix++) return false;
        size--;
    }
    return true;
}

bool boot_probe(const uint8 *blob, BootInfo *info)
{
    if (!blob || be32(blob) != 0xd00dfeed) return false;
    uint32 size = be32(blob + 4), pos = be32(blob + 8), strings = be32(blob + 12);
    uint32 nstrings = be32(blob + 32), len = be32(blob + 36);
    if (size < 40 || size > 2*1024*1024 || be32(blob + 20) < 17 ||
        pos > size || len > size - pos || strings > size || nstrings > size - strings)
        return false;

    const uint32 end = pos + len;
    enum { OTHER, CPU, RAM, SERIAL } node = OTHER;
    BootInfo result = {0};
    while (pos + 4 <= end) {
        uint32 tag = be32(blob + pos);
        pos += 4;
        if (tag == 1) {                 /* FDT_BEGIN_NODE */
            const uint8 *name = blob + pos;
            uint32 n = end - pos;
            if (starts(name,n,"cpu@")) node = CPU;
            else if (starts(name,n,"memory@")) node = RAM;
            else if (starts(name,n,"uart@") || starts(name,n,"serial@")) node = SERIAL;
            else node = OTHER;
            while (pos < end && blob[pos]) pos++;
            if (pos == end) return false;
            pos = (pos + 4) & ~3U;
        } else if (tag == 3) {          /* FDT_PROP */
            if (pos + 8 > end) return false;
            uint32 bytes = be32(blob + pos), off = be32(blob + pos + 4);
            pos += 8;
            if (bytes > end - pos || off >= nstrings) return false;
            const uint8 *key = blob + strings + off;
            uint32 remain = nstrings - off;
            if (node == CPU && remain >= 12 && starts(key,remain,"device_type") && !key[11] &&
                bytes == 4 && starts(blob + pos,bytes,"cpu") && !blob[pos+3])
                result.cpus++;
            if (remain >= 4 && starts(key,remain,"reg") && !key[3] && bytes == 16) {
                if (node == RAM) {
                    result.ram_base = be64(blob + pos);
                    result.ram_size = be64(blob + pos + 8);
                }
                if (node == SERIAL) result.uart = be64(blob + pos);
            }
            pos = (pos + bytes + 3) & ~3U;
        } else if (tag == 2) {          /* FDT_END_NODE */
            node = OTHER;               /* Properties precede child nodes. */
        } else if (tag == 9) {          /* FDT_END */
            if (!result.cpus || !result.ram_size || !result.uart) return false;
            *info = result;
            return true;
        } else if (tag != 4) {          /* FDT_NOP */
            return false;
        }
    }
    return false;
}
