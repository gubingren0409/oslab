#!/usr/bin/env python3
"""Build a reproducible, 128 KiB, 512-byte-sector FAT12 volume for the extra shell."""
from pathlib import Path
import struct
import sys

SECTOR = 512
DATA = 7  # boot, two FATs, 64 root entries
CHAIN = bytes(65 + i % 26 for i in range(9001))
WELCOME = b"ECNU OSLab: read-only FAT12\n"
NOTE = b"read from FAT12\nwrite to the lab filesystem\n"


def build(elf):
    data = bytearray(256 * SECTOR)
    data[:11] = b"\xeb\x3c\x90ECNULAB9"
    struct.pack_into("<HBHBHHBHHHII", data, 11, SECTOR, 1, 1, 2, 64, 256,
                     0xf8, 1, 16, 2, 0, 0)
    struct.pack_into("<BBBI11s8s", data, 36, 0x80, 0, 0x29, 0x20260009,
                     b"NO NAME    ", b"FAT12   ")
    data[510:512] = b"\x55\xaa"
    fat = bytearray(SECTOR)
    fat[0:3] = b"\xf8\xff\xff"

    def link(cluster, nxt):
        pos = cluster + cluster // 2
        word, = struct.unpack_from("<H", fat, pos)
        word = (word & 15) | (nxt << 4) if cluster % 2 else (word & 0xf000) | nxt
        struct.pack_into("<H", fat, pos, word)

    def entry(name, cluster, size=0, directory=False):
        base, _, ext = name.partition(".")
        if name in (".", ".."):
            base, ext = name, ""
        short = (base.ljust(8) + ext.ljust(3)).encode("ascii")
        return struct.pack("<11sB10xHHHI", short, 0x10 if directory else 0x20,
                           0, ((2026-1980) << 9) | 33, cluster, size)

    # Even clusters then odd ones. Correct reading cannot assume adjacency.
    free = iter([*range(4, 251, 2), *range(3, 251, 2)])

    def file(name, raw):
        blocks = [next(free) for _ in range((len(raw)+511)//512)]
        for i, cluster in enumerate(blocks):
            link(cluster, blocks[i+1] if i+1 < len(blocks) else 0xfff)
            pos = (DATA + cluster - 2)*SECTOR
            part = raw[i*SECTOR:(i+1)*SECTOR]
            data[pos:pos+len(part)] = part
        return entry(name, blocks[0] if blocks else 0, len(raw))

    link(2, 0xfff)
    docs = (entry(".", 2, directory=True) + entry("..", 0, directory=True) +
            file("NOTE.TXT", NOTE) + file("CHAIN.TXT", CHAIN))
    root = (entry("DOCS", 2, directory=True) + file("WELCOME.TXT", WELCOME) +
            file("ZERO.TXT", b"") + file("PS.ELF", elf))
    data[SECTOR:3*SECTOR] = fat + fat
    data[3*SECTOR:3*SECTOR+len(root)] = root
    data[DATA*SECTOR:DATA*SECTOR+len(docs)] = docs
    return data


if __name__ == "__main__":
    Path(sys.argv[2]).write_bytes(build(Path(sys.argv[1]).read_bytes()))
