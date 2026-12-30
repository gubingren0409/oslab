#!/usr/bin/env python3
"""Cross-read an independently formatted FAT volume, and reject malformed copies."""
import argparse
import hashlib
import json
from pathlib import Path
import shutil
import subprocess as sp
import tempfile

from mkfat12 import NOTE, WELCOME

if not __debug__:
    raise SystemExit("run without -O")
parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument("--external", action="store_true", help="also require dosfstools and mtools")
args = parser.parse_args()
flags = ["PLUS=1", "RAMDISK=1", "TEST=shell"]
target = Path(sp.check_output(["make", "-s", "print-target", *flags], text=True).strip())
image = target / "fat.img"
sp.run(["make", "-s", "-j4", *flags, str(image)], check=True)
src = image.read_bytes()
out = {"sha256": hashlib.sha256(src).hexdigest(), "files": {}, "rejected": []}
files = {"DOCS/CHAIN.TXT": (b"ABCDEFGHIJKLMNOPQRSTUVWXYZ"*347)[:9001],
         "DOCS/NOTE.TXT": NOTE, "WELCOME.TXT": WELCOME, "ZERO.TXT": b"",
         "PS.ELF": (target / "packed/ps.elf").read_bytes()}

with tempfile.TemporaryDirectory(dir=target) as tmp:
    root = Path(tmp)
    reader = root / "reader"
    sp.run(["gcc", "-std=c11", "-Wall", "-Wextra", "-Werror", "-O1", "-g", "-DOSLAB_FAT",
            "-fsanitize=address,undefined", "-fno-sanitize-recover=all", "-no-pie",
            "-Isrc/kernel/fs", "src/kernel/fs/fat12.c", "tests/fat12_host.c", "-o", reader],
           check=True)
    for path, data in files.items():
        assert sp.check_output([reader, image, *path.split("/")]) == data
        out["files"][path] = hashlib.sha256(data).hexdigest()
    bad = root / "bad.img"

    def reject(reason, data):
        bad.write_bytes(data)
        r = sp.run([reader, bad], capture_output=True)
        assert r.returncode == 1 and not r.stderr, (reason, r.returncode, r.stderr)
        out["rejected"].append(reason)

    reject("truncated", src[:-1])
    # Offsets refer to the deterministic seed volume in mkfat12.py.
    for reason, pos, wrong in [
            ("signature", 510, b"\0"), ("bad-cluster-size", 13, b"\3"),
            ("no-root", 17, b"\0\0"), ("mismatched-fat", 1025, b"\0"),
            ("oversized-file", 1536 + 32 + 28, b"\xff"*4),
            ("duplicate-name", 1536 + 64, b"WELCOME TXT"),
            ("short-name", 1536 + 32, b"A B     TXT"),
            ("directory-size", 1536 + 28, b"\x01"),
            ("cross-link", 1536 + 32 + 26, b"\x04\0")]:
        reject(reason, src[:pos] + wrong + src[pos+len(wrong):])
    for reason, value in [("cycle", 6), ("early-end", 0xfff), ("bad-cluster", 0xff7),
                          ("past-image", 251), ("unallocated", 0)]:
        damaged = bytearray(src)
        for base in (512, 1024):
            damaged[base+9] = value & 255
            damaged[base+10] = (damaged[base+10] & 240) | (value >> 8)
        reject(reason, damaged)
    if args.external:
        def tool(name):
            return shutil.which(name) or "/usr/sbin/" + name
        sp.run([tool("fsck.fat"), "-n", image], check=True)
        for path, data in files.items():
            assert sp.check_output(["mtype", "-i", image, "::/" + path]) == data, path
        other = root / "external.img"
        sp.run([tool("mkfs.fat"), "-C", "-F", "12", "-s", "2", "-r", "64", other, "512"], check=True)
        sp.run(["mmd", "-i", other, "::/DOCS"], check=True)
        # Force DOCS past its first 1024-byte cluster, then verify the last entry.
        short = [root / f"N{i}.TXT" for i in range(32)]
        for file in short:
            file.write_bytes(file.name.encode())
        sp.run(["mcopy", "-i", other, *short, "::/DOCS"], check=True)
        payload = bytes((i*17+9) % 256 for i in range(11557))
        (root / "probe").write_bytes(payload)
        sp.run(["mcopy", "-i", other, root / "probe", "::/DOCS/LAST.BIN"], check=True)
        assert sp.check_output([reader, other, "DOCS", "LAST.BIN"]) == payload
        out["external"] = {"fsck": "clean", "mtype": len(files), "mkfs.fat": "12",
                           "cluster": 1024, "payload_sha256": hashlib.sha256(payload).hexdigest()}
(target / "fat-audit.json").write_text(json.dumps(out, indent=2) + "\n")
print(f"PASS FAT12 files={len(files)} rejected={len(out['rejected'])} external={args.external}")
