#!/usr/bin/env python3
"""Run bounded regression images inside the course VMware Ubuntu environment."""
import argparse
import pathlib
import shutil
import re
import tempfile
import time
import subprocess

ROOT = pathlib.Path(__file__).resolve().parents[1]


def run_image(test, marker, harts=2, selftest=False, timeout=20):
    options = [f"TEST={test}", f"CPUNUM={harts}"]
    if selftest:
        options.append("SELFTEST=1")
    subprocess.run(["make", "-j2", "build", *options], cwd=ROOT, check=True,
                   stdout=subprocess.DEVNULL)
    target = ROOT / "target" / "qemu" / test
    if harts != 2:
        target = ROOT / "target" / "qemu" / f"hart{harts}" / test
    if selftest:
        target /= "selftest"
    command = ["qemu-system-riscv64", "-machine", "virt", "-bios", "default",
               "-kernel", str(target / "kernel/kernel-qemu.elf"), "-m", "130M",
               "-smp", str(harts), "-nographic"]
    # A PASS from the user program can precede the timer checks by two seconds.
    path = target / "test.log"
    cpus = [str(i) for i in range(harts)]
    required = [marker]
    if selftest:
        required.extend(["MEMORY_SELFTEST_PASS", f"MMAP_CONCURRENCY_PASS harts={harts}",
                         "TIMER_SELFTEST_PASS", "UART_SELFTEST_PASS"])
    with path.open("wb") as log, subprocess.Popen(
            command, cwd=ROOT, stdin=subprocess.PIPE, stdout=log, stderr=subprocess.STDOUT) as vm:
        try:
            deadline = time.monotonic() + timeout
            sent = False
            while vm.poll() is None and time.monotonic() < deadline:
                text = path.read_text(errors="replace")
                if "panic" in text or "_FAIL" in text:
                    break
                if selftest and not sent and "TIMER_SELFTEST_PASS" in text:
                    vm.stdin.write(b"A")
                    vm.stdin.flush()
                    sent = True
                if all(item in text for item in required):
                    time.sleep(.25)  # catch late fork output and failures
                    break
                time.sleep(.05)
        finally:
            if vm.poll() is None:
                vm.terminate()
            vm.wait(timeout=5)
    text = path.read_text(errors="replace")
    assert "panic" not in text and "_FAIL" not in text, text
    assert all(token in text for token in required), text
    assert sorted(re.findall(r"cpu (\d+) is booting with OpenSBI!", text)) == cpus, text
    if selftest:
        assert sorted(re.findall(r"TIMER_HART_PASS hart=(\d+)", text)) == cpus, text
        assert re.findall(r"SELFTEST_BOOT_HART=(\d+)", text) in [[cpu] for cpu in cpus], text
        irq = re.findall(r"UART_SELFTEST_PASS irq=10 hart=(\d+)", text)
        assert len(irq) == 1 and irq[0] in cpus, text
        timer = re.search(r"TIMER_SELFTEST_PASS ticks=20 interval=1000000 delta=(\d+)", text)
        assert timer and 20000000 <= int(timer[1]) < 40000000, text
    print(f"PASS {test}, harts={harts}, selftest={selftest}")
    return text


def check_other_branch(lab):
    """The old copy syscalls were retired in Lab6. Use the matching committed ABI."""
    branch = "lab-" + lab[-1]
    (ROOT / "target").mkdir(exist_ok=True)
    with tempfile.TemporaryDirectory(dir=ROOT / "target") as temp:
        if (ROOT / ".git").exists():
            for ref in ("refs/heads/" + branch, "refs/remotes/origin/" + branch):
                if subprocess.run(["git", "show-ref", "--verify", "--quiet", ref], cwd=ROOT).returncode == 0:
                    break
            else:
                raise SystemExit(f"Use a complete clone containing {branch}.")
            data = subprocess.check_output(["git", "archive", ref], cwd=ROOT)
            subprocess.run(["tar", "xf", "-"], input=data, cwd=temp, check=True)
        else:
            # The offline export contains sibling source trees and no Git metadata.
            ref = ROOT.parent / branch
            if not (ROOT.parent / "master/verify.py").is_file() or not (ref / "Makefile").is_file():
                raise SystemExit(f"Please run this test from a checkout of {branch}.")
            shutil.copytree(ref, temp, dirs_exist_ok=True, ignore=shutil.ignore_patterns(
                ".git", "target", "__pycache__"))
        print(f"Using {ref} in a temporary directory", flush=True)
        subprocess.run(["python3", "tools/test-labs.py", lab], cwd=temp, check=True)


if __name__ == "__main__":
    if not __debug__:
        raise SystemExit("run without -O")
    parser = argparse.ArgumentParser()
    parser.add_argument("lab", choices=["lab5", "lab6"])
    arguments = parser.parse_args()
    if arguments.lab == "lab5":
        check_other_branch("lab5")
    else:
        for harts in (1, 2):
            text = run_image("lab6", "LAB6_PASS", harts, selftest=True)
            assert text.index("LAB6_RUNNABLE_WHILE_SLEEP") < text.index("LAB6_SLEEP_WAKE"), text
            text = run_image("lab6_fork", "LAB6_FORK_PASS", harts)
            for level, expected in ((1, 1), (2, 2), (3, 4)):
                assert text.count(f"level-{level}!") == expected, text
            run_image("lab6_slots", "LAB6_SLOTS_PASS", harts)
            run_image("lab6_locks", "LAB6_LOCKS_PASS", harts, selftest=True)
            run_image("lab6_initexit", "LAB6_INITEXIT_PASS", harts)
