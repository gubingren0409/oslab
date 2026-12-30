#!/usr/bin/env python3
"""Filesystem tests; run inside the original VMware Ubuntu guest."""
import argparse
import pathlib
import subprocess
import time
import os
import re

ROOT = pathlib.Path(__file__).resolve().parents[1]
CACHE = pathlib.Path(os.environ.get("OSLAB_FS_CACHE", str(pathlib.Path.home() / ".cache/ecnu-oslab/lab789")))

# Send only the current line. On SMP a later UART echo can split an earlier write.
DIALOG = (("INPUT: \0", b"bad\x15helx\x7flo\r"), ("Q1: ", b"Hello\n"),
          ("Q2: ", b"Guess who I am\n"), ("Q3: ", b"How many free memory left\n"),
          ("Q4: ", b"Good job\n"))


def run(test, marker, harts=2, buffers=8, timeout=30, image=None, dialog=(), fs_test=0, ram=False, plus=False):
    options = [f"TEST={test}", f"CPUNUM={harts}", f"NBUFFER={buffers}", f"FS_TEST={fs_test}"]
    if plus:
        options.append("PLUS=1")
    if ram:
        options.append("RAMDISK=1")
    if test == "lab8":
        options.append("LEGACY_TEST=1")
    subprocess.run(["make", "-s", "-j2", "build", *options], cwd=ROOT, check=True)
    target = ROOT / subprocess.check_output(["make", "-s", "print-target", *options], cwd=ROOT, text=True).strip()
    CACHE.mkdir(parents=True, exist_ok=True)
    if not ram:
        image = image or CACHE / f"{test or 'default'}-{harts}-{time.time_ns()}.img"
        subprocess.run(["make", "-s", "disk", f"DISKIMG={image}", *options], cwd=ROOT, check=True)
    command = ["qemu-system-riscv64", "-machine", "virt", "-bios", "default", "-kernel",
               str(target / "kernel/kernel-qemu.elf"), "-m", "130M", "-smp", str(harts),
               "-nographic"]
    if not ram:
        command += ["-drive", f"file={image},if=none,format=raw,id=fs0",
                    "-device", "virtio-blk-device,drive=fs0,bus=virtio-mmio-bus.0"]
    log_path = target / ("test-" + image.stem + ".log" if fs_test == 2 else "test.log")
    with log_path.open("wb") as log:
        p = subprocess.Popen(command, cwd=ROOT, stdin=subprocess.PIPE, stdout=log, stderr=subprocess.STDOUT)
        deadline = time.monotonic() + timeout
        while p.poll() is None and time.monotonic() < deadline:
            text = log_path.read_text(errors="replace")
            if dialog and dialog[0][0] in text:
                p.stdin.write(dialog[0][1])
                p.stdin.flush()
                dialog = dialog[1:]
            if marker in text or "panic" in text or "_FAIL" in text:
                break
            time.sleep(0.1)
        if p.poll() is None:
            p.terminate()
        p.wait(timeout=5)
        p.stdin.close()
    text = log_path.read_text(errors="replace")
    assert not dialog, (dialog[0][0], text)
    assert ("RAMDISK: volatile" in text) == ram, text
    assert marker in text and "panic" not in text and "_FAIL" not in text, text
    assert sorted(re.findall(r"cpu (\d+) is booting with OpenSBI!",text)) == [str(i) for i in range(harts)],text
    if fs_test == 1:
        for token in ("LAB8_SMALL_PASS", "LAB8_BIG_PROGRESS chunks=10000", "LAB8_BIG_PASS"):
            assert token in text, text
    if fs_test == 2:
        assert re.search(r"LAB8_FULL_PASS pages=\d+\s", text), text
    print(f"PASS {test or 'default'}, harts={harts}, buffers={buffers}, image={image}", flush=True)
    return text, image

if __name__ == "__main__":
    if not __debug__:
        raise SystemExit("test assertions require Python without -O")
    parser = argparse.ArgumentParser()
    parser.add_argument("lab", choices=["lab8", "lab8-full", "lab9", "lab9-ram", "lab9-default"])
    parser.add_argument("--plus", action="store_true", help="also exercise the optional Lab9 kernel")
    args = parser.parse_args()
    if args.plus and not args.lab.startswith("lab9"):
        parser.error("--plus requires a Lab9 workload")
    CACHE.mkdir(parents=True,exist_ok=True)
    if args.lab == "lab8":
        for harts in (1, 2):
            run("lab8", "LAB8_PASS", harts, buffers=64, fs_test=1, timeout=900)
    if args.lab in ("lab8", "lab8-full"):
        options=["TEST=lab8", "NBUFFER=8", "FS_TEST=2"]
        subprocess.run(["make", "-s", "-j2", "build", *options], cwd=ROOT, check=True)
        target=ROOT/subprocess.check_output(["make", "-s", "print-target", *options],cwd=ROOT,text=True).strip()
        subprocess.run(["make", "-s", str(target.relative_to(ROOT)/"mkfs"), *options],cwd=ROOT,check=True)
        # Lab9 also creates the one-block /dev directory during mount.
        for blocks in (19,2069):
            image=CACHE/f"full-{blocks}-{time.time_ns()}.img"
            subprocess.run([str(target/"mkfs"),str(image),str(blocks)],check=True)
            run("lab8","LAB8_FULL_PASS",image=image,fs_test=2,timeout=60)
    if args.lab in ("lab9", "lab9-ram", "lab9-default"):
        ram = args.lab == "lab9-ram"
        test, buffers = ("lab9", 64) if args.lab == "lab9" else ("", 16384)
        for harts in (1, 2):
            text,image=run(test,"LAB9_PASS",harts,buffers=buffers,timeout=300,ram=ram,plus=args.plus,
                dialog=DIALOG)
            for marker in ("COURSE_TEST_1_PASS","COURSE_TEST_2_PASS","COURSE_TEST_3_PASS","COURSE_TEST_4_PASS",
                           "LAB9_REMOVED_CWD_PASS","LAB9_EDGE_PASS","LAB9_ELF_PASS","LAB9_LAST_CLOSE_PASS rounds=8","LAB9_FS_PASS","Hi, I am gpt0!","Thanks for your kind words!"):
                assert marker in text,text
            assert "OUTPUT: \x00hello\n" in text,text
            assert "ERROR: hello\n" in text, text
            for prompt, reply in DIALOG[1:]:
                assert prompt + reply.decode() in text, text
            for token in ("get 4 argument:", "arg 1 = 111", "arg 2 = 222", "arg 3 = 333",
                          "Your procid is ", "free pages in user space!"):
                assert token in text, text
            assert re.findall("user exception: ([^\\n]+)", text) == [
                "store/AMO page fault", "load page fault"], text
            if ram:
                continue  # No persistent device. test-shell.py --ramdisk checks a fresh boot.
            run("lab9_persist","LAB9_COLD_PASS",3-harts,buffers=buffers,timeout=30,image=image,plus=args.plus)
            options=[f"TEST={test}",f"CPUNUM={harts}",f"NBUFFER={buffers}"]
            if args.plus:
                options.append("PLUS=1")
            target=ROOT/subprocess.check_output(["make","-s","print-target",*options],cwd=ROOT,text=True).strip()
            audit=subprocess.check_output(["python3","tools/check-fs-image.py",str(image),
                "--program-dir",str(target/("packed" if args.plus else "user"))],cwd=ROOT,text=True)
            (target/"image-audit.json").write_text(audit)
            print(f"PASS image audit, harts={harts}",flush=True)
