#!/usr/bin/env python3
"""Filesystem tests; run inside the original VMware Ubuntu guest."""
import argparse
import pathlib
import subprocess
import time
import os
import re
import struct

ROOT = pathlib.Path(__file__).resolve().parents[1]
CACHE = pathlib.Path(os.getenv("OSLAB_FS_CACHE", pathlib.Path.home() / ".cache/ecnu-oslab/lab789"))


def check_order(text, image, buffers):
    """Match the five bitmap results and all six GET/PUT/FLUSH snapshots."""
    with image.open("rb") as f:
        sb = struct.unpack("<12I", f.read(48))
        assert sb[0] == 0x12341234 and sb[1] == 4096 and f.seek(0, 2) == sb[2] * 4096
        for first, count in ((sb[4], sb[5]), (sb[8], sb[9])):
            f.seek(first * 4096)
            assert f.read(count * 4096) == bytes(count * 4096), "bitmap leak"
        f.seek(5000 * 4096)
        assert f.read(4096) == bytes((i * 17 + 3) % 256 for i in range(4096))
    assert f"data region:  block[{sb[10]} - {sb[2]-1}]" in text
    bitmap = [(k, list(map(int, bits.split()))) for k, bits in
              re.findall(r"^(data|inode) bitmap allocated:([^\n]*)$", text, re.M)]
    blocks = list(range(sb[10], sb[10] + 20))
    assert bitmap == [("data", blocks), ("data", blocks[1::2]), ("data", []),
                      ("inode", list(range(20))), ("inode", [])], bitmap
    if buffers != 8:
        return
    assert "LAB7_CAPACITY_PASS" in text
    lines = re.findall(r"^(active|inactive) list:(.*) total=(\d+)$", text, re.M)
    assert len(lines) == 12, lines
    active = [[], [], [], [5000, 5003, 5007, 5002, 5004], [5003, 5002], [5003, 5002]]
    for i, expected in enumerate(active):
        ids = set()
        for j, state in enumerate(("active", "inactive")):
            tag, raw, count = lines[2*i + j]
            rows = re.findall(r"(\d+)\(ref=(\d+),block=(-?\d+),data=0x([0-9a-fA-F]+)\)", raw)
            assert tag == state and len(rows) == int(count), (i, raw)
            ids.update(int(r[0]) for r in rows)
            assert all(int(r[1]) == 1-j for r in rows)
            order = [int(r[2]) for r in rows]
            resident = [int(r[2]) for r in rows if int(r[3], 16)]
            if state == "active":
                assert order == expected == resident, (i, order, resident)
            elif i in (1, 2):
                assert order[0] == 5000 and 5000 in resident
            elif i >= 4:
                assert order[:3] == [5004, 5000, 5007]
                assert resident == (order[:3] if i == 4 else [])
        assert ids == set(range(8)), ids
    print("PASS 5 bitmap snapshots, 6 LRU snapshots and 8-slot exhaustion/recovery")


def run(test, marker, harts=2, buffers=8, timeout=30, image=None):
    options = [f"TEST={test}", f"CPUNUM={harts}", f"NBUFFER={buffers}"]
    subprocess.run(["make", "-s", "-j2", "build", *options], cwd=ROOT, check=True)
    target = ROOT / subprocess.check_output(["make", "-s", "print-target", *options], cwd=ROOT, text=True).strip()
    CACHE.mkdir(parents=True, exist_ok=True)
    image = image or CACHE / f"{test}-{harts}-{time.time_ns()}.img"
    subprocess.run(["make", "-s", "disk", f"DISKIMG={image}", *options], cwd=ROOT, check=True)
    command = ["qemu-system-riscv64", "-machine", "virt", "-bios", "default", "-kernel",
               str(target / "kernel/kernel-qemu.elf"), "-m", "130M", "-smp", str(harts),
               "-nographic", "-drive", f"file={image},if=none,format=raw,id=fs0",
               "-device", "virtio-blk-device,drive=fs0,bus=virtio-mmio-bus.0"]
    path = target / "test.log"
    with path.open("wb") as log:
        p = subprocess.Popen(command, cwd=ROOT, stdin=subprocess.DEVNULL, stdout=log,
                             stderr=subprocess.STDOUT)
        try:
            deadline = time.monotonic() + timeout
            while p.poll() is None and time.monotonic() < deadline:
                text = path.read_text(errors="replace")
                if marker in text or "panic" in text or "_FAIL" in text:
                    break
                time.sleep(.05)
        finally:
            if p.poll() is None:
                p.terminate()
            p.wait(timeout=5)
    text = path.read_text(errors="replace")
    assert marker in text and "panic" not in text and "_FAIL" not in text, text
    assert sorted(re.findall(r"cpu (\d+) is booting with OpenSBI!", text)) == [str(i) for i in range(harts)]
    if test == "lab7":
        check_order(text, image, buffers)
    print(f"PASS {test}, harts={harts}, buffers={buffers}, image={image}", flush=True)
    return text, image

def bitmap_test():
        options = ["TEST=lab7_bitmap", "NBUFFER=8"]
        subprocess.run(["make", "-s", "-j2", "build", *options], cwd=ROOT, check=True)
        target = ROOT / subprocess.check_output(["make", "-s", "print-target", *options], cwd=ROOT, text=True).strip()
        subprocess.run(["make", "-s", str(target.relative_to(ROOT) / "mkfs"), *options], cwd=ROOT, check=True)
        image = CACHE / f"bitmap-{time.time_ns()}.img"
        subprocess.run([str(target / "mkfs"), str(image), "65537", "65537"], check=True)
        with image.open("r+b") as f:
            sb = struct.unpack("<12I", f.read(48))
            for start in (sb[4], sb[8]):
                for block in range(3):
                    data = bytearray(b"\xff" * 4096)
                    for bit in (32767, 32768, 65536):
                        if bit // 32768 == block:
                            data[bit % 32768 // 8] &= ~(1 << (bit % 8))
                    f.seek((start + block) * 4096)
                    f.write(data)
        run("lab7_bitmap", "LAB7_BITMAP_PASS", image=image, timeout=30)

if __name__ == "__main__":
    if not __debug__:
        raise SystemExit("test assertions require Python without -O")
    parser = argparse.ArgumentParser()
    parser.add_argument("lab", choices=["lab7", "bitmap"])
    args = parser.parse_args()
    if args.lab == "lab7":
        for harts in (1, 2):
            run(args.lab, args.lab.upper()+"_PASS", harts, timeout=30)
        run("lab7", "LAB7_PASS", buffers=16384, timeout=30)
    bitmap_test()
