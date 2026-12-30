"""Separate archived serial evidence from newly built (not booted) VF2 images."""
import argparse
import hashlib
from pathlib import Path
import json
import re
import subprocess as sp
import zlib


def serial(text, name, crc):
    assert "panic" not in text and "_FAIL" not in text and "BOOT fail" not in text
    assert re.findall(r"crc32 for 40200000 .*?==> ([a-fA-F0-9]{8})", text.lower()) == [crc]
    assert text.count(name.upper() + "_PASS") == 1
    for token in ("MEMORY_SELFTEST_PASS", "MMAP_CONCURRENCY_PASS harts=4"):
        assert text.count(token) == 1, token
    active = [1, 2, 3, 4]
    for pattern in (r"cpu (\d+) is booting with OpenSBI!", r"TIMER_HART_PASS hart=(\d+)"):
        assert sorted(map(int, re.findall(pattern, text))) == active
    boot, = re.findall(r"SELFTEST_BOOT_HART=(\d+)", text)
    delta, = re.findall(r"TIMER_SELFTEST_PASS ticks=20 interval=400000 delta=(\d+)", text)
    irq, = re.findall(r"UART_SELFTEST_PASS irq=32 hart=(\d+)", text)
    assert int(boot) in active and int(irq) in active and 8000000 <= int(delta) <= 10000000
    return dict(boot_hart=int(boot), active_harts=active, timer_delta=int(delta),
                timer_ticks=20, timer_interval=400000, uart_irq=32, uart_hart=int(irq))


def serial_plus(text, crc, length):
    """Require a single RAM boot, the exact upload and five completed commands."""
    text = text.replace("\r", "")
    assert not any(bad in text for bad in ("panic", "_FAIL", "BOOT fail", "ERROR:", "user exception"))
    rows = re.findall(r"crc32 for 40200000 \.\.\. ([a-f0-9]+) ==> ([a-f0-9]{8})", text.lower())
    assert rows == [(f"{0x40200000 + length - 1:x}", crc)], rows
    assert text.count("booti 0x40200000 - 0x4a000000") == 1
    _, boot = text.split("booti 0x40200000 - 0x4a000000")
    assert "crc32 for 40200000" not in boot.lower()
    harts = sorted(map(int, re.findall(r"cpu (\d+) is booting with OpenSBI!", boot)))
    assert harts == [1, 2, 3, 4], harts
    assert boot.count("RAMDISK: volatile filesystem, no storage I/O") == 1
    assert boot.count("VFS: /fat FAT12 read-only nodes=7") == 1
    segments = boot.split("oslab$ ")[1:-1]
    def reply(command):
        matches = [line[len(command)+1:] for line in segments if line.startswith(command+"\n")]
        assert len(matches) == 1, (command, len(matches))
        return matches[0]
    demo = reply("demo")
    assert demo.endswith("DEMO_PASS checks=7 user_pages_restored=1\nexit 0\n")
    flags = re.findall(r"^([A-Z0-9]+)_PASS ", demo, re.M)
    assert flags == ["COW", "MAP", "MLFQ", "PIPE", "IO", "KTHREAD", "FAT", "DEMO"], flags
    assert "fork pages=128 shared=128 " in demo and "wait balance kernel=0 user=0" in demo
    assert reply("cat abcd.txt|cat|cat|wc") == "0 1 13000\n"
    assert reply("cat /fat/docs/note.txt|wc") == "2 8 44\n"
    assert reply("crc32 /fat/docs/chain.txt") == "120f2c9a  /fat/docs/chain.txt\nexit 0\n"
    ps = reply("/fat/ps.elf")
    assert "PID STATE Q TICKS RUNS NAME\n" in ps and ps.endswith(" ps.elf\nexit 0\n")
    return dict(active_harts=harts, commands=5, checks=flags, crc32=crc, media="RAM")


def archive(n, src, out):
    folder = src / "docs/validation"
    records = json.loads((folder / "vf2-results.json").read_text())
    key = f"lab{n}"
    results = []
    for row in records["board_runs"]:
        if not row["test"].startswith(key):
            continue
        log = (folder / "serial" / (row["label"] + ".txt")).read_bytes()
        observed = serial(log.decode(), row["test"], row["image_crc32"])
        assert row["status"] == "passed" and all(row[k] == v for k, v in observed.items())
        results.append(dict(label=row["label"], test=row["test"], crc32=row["image_crc32"],
                            log_sha256=hashlib.sha256(log).hexdigest(), **observed))
    assert len(set(x["label"] for x in results)) == len(results) == (4 if n == 5 else 9)
    assert {x["boot_hart"] for x in results if x["test"] == key} == {1, 2, 3, 4}
    commit = records["kernel_source_commits"][key]
    summary = dict(source=commit, evidence="historical", runs=results)
    (out / "vf2-history.json").write_text(json.dumps(summary, indent=2) + "\n")
    print(f"Verified {len(results)} historical VF2 serial captures from {commit}")


def build(src, opts):
    args = ["PLATFORM=vf2", *opts]
    sp.run(["make", "-s", "-j4", "build", *args], cwd=src, check=True)
    path = sp.check_output(["make", "-s", "print-target", *args], cwd=src, text=True)
    prefix = src.resolve() / path.strip() / "kernel/kernel-vf2"
    check = sp.check_output(["python3", "tools/check-vf2-image.py", prefix], cwd=src)
    result = json.loads(check)
    data = prefix.with_suffix(".bin").read_bytes()
    assert result["sha256"] == hashlib.sha256(data).hexdigest()
    result.pop("prefix")
    result.update(crc32=f"{zlib.crc32(data):08x}", length_hex=f"{len(data):x}", make=args,
                  execution="NOT_RUN_ON_HARDWARE")
    return data, result


def check(n, src, out):
    if n in (5, 6):
        archive(n, src, out)
        cases = [(f"lab{n}-selftest", [f"TEST=lab{n}", "SELFTEST=1"])]
    elif n == 9:
        cases = [("lab9-ram", ["RAMDISK=1"]),
                 ("lab9-shell", ["RAMDISK=1", "TEST=shell"]),
                 ("lab9-plus", ["RAMDISK=1", "TEST=shell", "PLUS=1"])]
    else:
        return
    folder = out / "vf2"
    folder.mkdir()
    images = {}
    for name, opts in cases:
        data, result = build(src, opts)
        (folder / (name + ".bin")).write_bytes(data)
        print(f"VF2 build only {name} {len(data)} bytes crc32={result['crc32']}")
        images[name] = result
    (folder / "images.json").write_text(json.dumps(images, indent=2) + "\n")

if __name__ == "__main__":
    parser = argparse.ArgumentParser(description="Check a Lab5/6 SELFTEST or Lab9 extension VF2 serial capture, read-only.")
    parser.add_argument("binary", type=Path, help="lab5-selftest.bin, lab6-selftest.bin or lab9-plus.bin")
    parser.add_argument("log", type=Path)
    args = parser.parse_args()
    if not __debug__ or args.binary.stem not in ("lab5-selftest", "lab6-selftest", "lab9-plus"):
        parser.error("use a supported VF2 image and Python without -O")
    raw = args.binary.read_bytes()
    meta = json.loads(args.binary.with_name("images.json").read_text())[args.binary.stem]
    assert hashlib.sha256(raw).hexdigest() == meta["sha256"]
    name = args.binary.stem.split("-")[0]
    text = args.log.read_text(errors="replace")
    crc = f"{zlib.crc32(raw):08x}"
    assert crc == meta["crc32"] and len(raw) == meta["file_size"]
    result = serial_plus(text, crc, len(raw)) if name == "lab9" else serial(text, name, crc)
    result.update(image_sha256=meta["sha256"], log_sha256=hashlib.sha256(args.log.read_bytes()).hexdigest())
    print(json.dumps(result, indent=2))
