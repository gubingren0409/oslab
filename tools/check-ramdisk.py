#!/usr/bin/env python3
"""Build the read/write RAM demo and check the exact boot payload without any device."""
import argparse
import hashlib
import json
from pathlib import Path
import struct
import subprocess as sp
import zlib

ROOT = Path(__file__).resolve().parents[1]


def check(platform, test, plus):
    opts = [f"PLATFORM={platform}", "RAMDISK=1", f"TEST={test}"]
    if plus:
        opts.append("PLUS=1")
    sp.run(["make", "-s", "-j4", "build", *opts], cwd=ROOT, check=True)
    folder = ROOT / sp.check_output(["make", "-s", "print-target", *opts], cwd=ROOT, text=True).strip()
    prefix = folder / "kernel" / ("kernel-" + platform)
    syms = {}
    for line in sp.check_output(["riscv64-linux-gnu-nm", prefix.with_suffix(".elf")],
                                text=True).splitlines():
        fields = line.split()
        if len(fields) == 3:
            syms[fields[2]] = int(fields[0], 16)
    assert not any(s.startswith(("virtio_disk_", "sdio_disk_")) for s in syms)
    start, end = syms["ramdisk_begin"], syms["ramdisk_end"]
    assert syms["KERNEL_DATA"] <= start < end <= syms["BSS_BEGIN"] and start % 4096 == 0
    template = (folder / "template.img").read_bytes()
    assert end - start == len(template) == 263 * 4096
    assert struct.unpack_from("<4I", template) == (0x12341234, 4096, 263, 256)
    if platform == "vf2":
        report = json.loads(sp.check_output(["python3", "tools/check-vf2-image.py", prefix], cwd=ROOT))
        image = prefix.with_suffix(".bin").read_bytes()
    else:
        run = sp.check_output(["make", "-s", "-n", "run", *opts], cwd=ROOT, text=True)
        assert "-drive" not in run and "virtio-blk" not in run and "qemu-system-riscv64" in run
        binary = folder / "kernel/kernel-qemu.bin"
        sp.run(["riscv64-linux-gnu-objcopy", "-O", "binary", prefix.with_suffix(".elf"), binary],
               check=True)
        image = binary.read_bytes()
        report = {"sha256": hashlib.sha256(image).hexdigest(), "file_size": len(image)}
    base = syms["_entry"]
    assert image[start-base:end-base] == template
    if plus and test == "shell":
        fat = (folder / "fat.img").read_bytes()
        assert len(fat) == 128*1024
        assert image[syms["fat_disk_begin"]-base:syms["fat_disk_end"]-base] == fat
        report.update(fat_sha256=hashlib.sha256(fat).hexdigest(), fat_bytes=len(fat))
    else:
        assert "fat_disk_begin" not in syms
    report.update(entry=hex(base), disk_bytes=len(template), crc32=f"{zlib.crc32(image):08x}",
                  storage_driver=False, template_sha256=hashlib.sha256(template).hexdigest())
    (folder / "ramdisk-audit.json").write_text(json.dumps(report, indent=2) + "\n")
    print(f"PASS {platform} {test or 'default'} embedded disk, size={len(image)}, crc32={report['crc32']}")


if __name__ == "__main__":
    if not __debug__:
        raise SystemExit("run without -O")
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--plus", action="store_true")
    args = parser.parse_args()
    for board in ("qemu", "vf2"):
        for name in ("", "shell"):
            check(board, name, args.plus)
