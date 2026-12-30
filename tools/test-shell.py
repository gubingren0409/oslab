#!/usr/bin/env python3
"""Drive the actual Lab9 serial console. Only create and change new test images."""
import argparse
import os
from pathlib import Path
import re
import subprocess as sp
import time

ROOT = Path(__file__).resolve().parents[1]
CACHE = Path(os.getenv("OSLAB_FS_CACHE", Path.home() / ".cache/ecnu-oslab/lab789"))
PROMPT = b"oslab$ "


def boot(image, harts, cold, variant="base"):
    opts = ["TEST=shell", f"CPUNUM={harts}"]
    if variant != "base":
        import plus_checks
        opts.append("PLUS=1")
        if variant in ("control", "eager"):
            opts.append("COW=0")
        if variant in ("control", "rr"):
            opts.append("MLFQ=0")
        if variant == "selftest":
            opts.append("SELFTEST=1")
    opts += ["RAMDISK=1"] if image is None else [f"DISKIMG={image}"]
    sp.run(["make", "-s", "-j4", "build", "disk", *opts],
           cwd=ROOT, check=True)
    target = ROOT / sp.check_output(["make", "-s", "print-target", *opts],
                                    cwd=ROOT, text=True).strip()
    cmd = ["qemu-system-riscv64", "-machine", "virt", "-bios", "default", "-kernel",
           str(target / "kernel/kernel-qemu.elf"), "-m", "130M", "-smp", str(harts),
           "-nographic"]
    if image is not None:
        cmd += ["-drive", f"file={image},if=none,format=raw,id=fs0",
                "-device", "virtio-blk-device,drive=fs0,bus=virtio-mmio-bus.0"]
    log = target / ("cold.log" if cold else "first.log")
    if variant == "present":
        log = target / f"presentation-{time.time_ns()}.log"
    with log.open("wb") as fd, sp.Popen(cmd, stdin=sp.PIPE, stdout=fd, stderr=sp.STDOUT) as vm:
        offset = 0

        def until(end):
            nonlocal offset
            deadline = time.monotonic() + (45 if variant != "base" else 15)
            while time.monotonic() < deadline:
                data = log.read_bytes()[offset:]
                if b"panic" in data or vm.poll() is not None:
                    break
                if end in data:
                    offset += data.index(end) + len(end)
                    return data[:data.index(end)].replace(b"\r", b"")
                time.sleep(.01)
            raise AssertionError((log, end, data[-400:]))

        def send(line, expected=b"", end=PROMPT):
            if variant == "present":
                print("oslab$ " + line.decode(), flush=True)
            vm.stdin.write(line + b"\n")
            vm.stdin.flush()
            reply = until(end)
            assert reply.startswith(line + b"\n"), reply
            body = reply[len(line) + 1:]
            if variant == "present" and body:
                print(body.decode(), end="", flush=True)
            assert expected in body, (line, body, expected)
            assert body.count(b"ERROR: ") <= 1, body
            if not expected:
                assert not body, (line, body)
            return body

        try:
            banner = until(PROMPT)
            assert sorted(re.findall(rb"cpu (\d+) is booting with OpenSBI!", banner)) == [
                str(i).encode() for i in range(harts)]
            assert (b"RAMDISK: volatile" in banner) == (image is None), banner
            assert (b"VFS: /fat FAT12 read-only nodes=7\n" in banner) == (variant != "base"), banner
            assert (b"virtio: buddy queue pages=2 aligned=1" in banner) == (variant != "base" and image is not None)
            if variant == "present":
                print(banner.decode(errors="replace"), end="", flush=True)
                plus_checks.present(send)
            elif variant in ("control", "eager", "rr"):
                plus_checks.control(send, variant)
            elif variant == "selftest":
                assert re.search(rb"BUDDY_PASS pages=1024 fragmented=512 largest=(512|1024) restored=1", banner)
                assert f"BUDDY_CONCURRENCY_PASS harts={harts} pages={(1<<harts)-1}".encode() in banner
                assert b"COW_ROLLBACK_PASS table_oom=1 split_oom=1 last_owner=1" in banner
                assert b"MEMORY_SELFTEST_PASS" in banner
                assert f"MMAP_CONCURRENCY_PASS harts={harts}".encode() in banner
            elif not cold:
                if variant == "plus" and image is None:
                    plus_checks.control(send, "plus")
                send(b"help", b"cat FILE")
                send(b"pwd", b"/\n")
                send(b"ls", b"sh\n")
                send(b"mkdir detached")
                send(b"cd detached")
                send(b"rm /detached")
                send(b"write lost data", b"ERROR: write failed")
                send(b"mkdir sub", b"ERROR: mkdir failed")
                send(b"ln /test_1 lost-link", b"ERROR: ln failed")
                send(b"pwd", b"ERROR: pwd failed")
                send(b"cd /")
                send(b"mkdir notes")
                send(b"cd notes")
                send(b"pwd", b"/notes\n")
                send(b"write before 'hello world'")
                send(b"write before bad", b"failed")
                send(b"append before next")
                send(b"ln before after")
                send(b"stat after", b"nlink = 2, size = 17")
                send(b"rm before")
                send(b"cat after", b"hello world\nnext\n")
                send(b"cat before", b"failed")
                send(b"cd ..")
                send(b"rm notes", b"failed")
                send(b"cd missing", b"failed")
                send(b"pwd", b"/\n")
                send(b"cat /dev/zero", b"failed")
                send(b"write skip 'open", b"invalid arguments")
                send(b"a " * 32 + b"a", b"invalid arguments")
                # Wait until a full UART line has been delivered before sending its tail.
                vm.stdin.write(b"x" * 128)
                vm.stdin.flush()
                until(b"x" * 128)
                time.sleep(.05)
                send(b"rm notes/after", b"line too long")
                send(b"/missing", b"exit 127")
                reply = send(b'/test_1 red "blue sky"', b"get 3 argument:", end=b"INPUT: \0")
                assert b"arg 1 = red\narg 2 = blue sky\n" in reply
                send(b"result", b"OUTPUT: \0result\nERROR: result\nexit 0")
                send(b"/test_1", b"get 1 argument:", end=b"INPUT: \0")
                full = b"k" * 126
                assert send(full, b"exit 0") == b"OUTPUT: \0" + full + b"\nERROR: " + full + b"\nexit 0\n"
                if variant == "plus":
                    plus_checks.first(send, stress=image is None)
            elif image is None:
                send(b"cd /notes", b"ERROR: cd failed")
                send(b"pwd", b"/\n")
            else:
                send(b"cd /notes")
                send(b"ls", b"after\n")
                send(b"stat after", b"nlink = 1, size = 17")
                send(b"cat after", b"hello world\nnext\n")
                send(b"append after cold")
                send(b"cat after", b"hello world\nnext\ncold\n")
                if variant == "plus":
                    plus_checks.cold(send)
            send(b"exit", end=b"shell exited\n")
        finally:
            if vm.poll() is None:
                vm.terminate()
            vm.wait(timeout=5)
    print(f"PASS {log}", flush=True)
    return target


if __name__ == "__main__":
    if not __debug__:
        raise SystemExit("run without -O")
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--ramdisk", action="store_true", help="check reset to an empty workspace")
    parser.add_argument("--plus", action="store_true", help="also verify the optional Lab9 extensions")
    parser.add_argument("--four", action="store_true", help="four-hart extension rehearsal on QEMU virt")
    parser.add_argument("--present", type=int, choices=[1, 2, 4], help="show a live RAM-only QEMU session")
    args = parser.parse_args()
    if args.present:
        if args.four or args.ramdisk or args.plus:
            parser.error("--present takes only the hart count")
        boot(None, args.present, False, "present")
        raise SystemExit(0)
    if args.four and not (args.plus and args.ramdisk):
        parser.error("--four requires --plus --ramdisk")
    variant = "plus" if args.plus else "base"
    ram = args.ramdisk
    if not ram:
        CACHE.mkdir(parents=True, exist_ok=True)
    for harts in ((4,) if args.four else (1, 2)):
        image = None if ram else CACHE / f"sh-{harts}-{time.time_ns()}.img"
        target = boot(image, harts, False, variant)
        if ram:
            boot(None, harts, True, variant)
            if args.plus:
                import plus_checks
                matrix = {"plus": target}
                for mode in ("control", "eager", "rr"):
                    matrix[mode] = boot(None, harts, False, mode)
                plus_checks.compare(harts, matrix)
                boot(None, harts, False, "selftest")
            print(f"PASS RAM shell {harts} harts, changes lost on reboot", flush=True)
            continue
        boot(image, 3 - harts, True, variant)
        audit = sp.check_output(["python3", "tools/check-fs-image.py", str(image),
                                 "--program-dir", str(target / ("packed" if args.plus else "user")),
                                 "--shell"] + (["--plus"] if args.plus else []), cwd=ROOT)
        (target / "shell-audit.json").write_bytes(audit)
        print(f"PASS shell image {harts} -> {3-harts} harts and offline audit", flush=True)
