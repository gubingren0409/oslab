#!/usr/bin/env python3
"""Verify course branches from a clone or from the flat offline submission on Ubuntu."""
import argparse
from contextlib import redirect_stdout
import hashlib
import importlib.util
import json
import os
from pathlib import Path
import shutil
import subprocess as sp
import sys
import tempfile
import traceback

sys.dont_write_bytecode = True
from checks import board, boot, early, lastclose

ROOT = Path(__file__).resolve().parent


def export(n, src):
    branch = f"lab-{n}"
    if not (ROOT / ".git").exists():
        # Offline ZIP, already exported by branch. Do not depend on a parent repo.
        src_tree = ROOT.parent / branch
        shutil.copytree(src_tree, src, ignore=shutil.ignore_patterns(".git", "target", "__pycache__"))
        name = branch
    else:
        src.mkdir()
        for ref in ("refs/heads/" + branch, "refs/remotes/origin/" + branch):
            if sp.run(["git", "show-ref", "--verify", "--quiet", ref], cwd=ROOT).returncode == 0:
                break
        else:
            raise RuntimeError(f"missing {branch}, use a full clone or the offline ZIP")
        name = sp.check_output(["git", "rev-parse", ref], text=True, cwd=ROOT).strip()
        archive = sp.check_output(["git", "archive", name], cwd=ROOT)
        sp.run(["tar", "xf", "-"], input=archive, cwd=src, check=True)
    if not (src / "Makefile").is_file() or not (src / "README.md").is_file():
        raise ValueError("incomplete " + branch)
    return name


def manifest(folder):
    return "".join(f"{hashlib.sha256(p.read_bytes()).hexdigest()}  {p.relative_to(folder)}\n"
                   for p in sorted(folder.rglob("*")) if p.is_file() and
                   p.relative_to(folder).parts[0] != "target")


def tasks(n, src, folder, out, smoke, uboot):
    def run(*args, error=None):
        print("+", *args, flush=True)
        job = sp.run(args, cwd=src, stdout=sp.PIPE, stderr=sp.STDOUT, text=True)
        print(job.stdout, end="", flush=True)
        if error is None:
            job.check_returncode()
        elif job.returncode == 0 or error not in job.stdout:
            raise AssertionError(f"expected rejection containing {error!r}")

    run("make", "-s", "-j4", "build")
    run("make", "-s")  # dependency files must not change the default target
    boot.check(n, src, out)
    if smoke:
        return
    if n == 1:
        run("make", "-s", "-j4", "efi")
        if uboot:
            run("make", "-s", "check-efi", f"UBOOT={uboot}")
    if n <= 4:
        early.check(n, src, folder / "fixtures")
        return

    run("make", "-s", "-j4", "build", "PLATFORM=vf2")
    dest = sp.check_output(["make", "-s", "print-target", "PLATFORM=vf2"],
                           cwd=src, text=True).strip()
    run("python3", "tools/check-vf2-image.py", dest + "/kernel/kernel-vf2")
    run("make", "-s", "-j4", "build", "PLATFORM=qemu")
    for target in ("run", "debug"):
        run("make", "-s", target, "PLATFORM=vf2", error="use U-Boot booti")
    run("make", "-s", "build", "PLATFORM=bad", error="unsupported PLATFORM")
    if n == 5:
        run("make", "-s", "build", "CPUNUM=1", error="requires CPUNUM=2")
    if n >= 7:
        run("python3", "-u", "tools/test-labs.py", "lab6")
    run("make", "-s", "check")
    if n == 8:
        run("python3", "-u", "tools/test-fs.py", "lab7")
    if n in (7, 8):
        for harts, rounds in [(1, 1), (2, 3)]:
            run("python3", "-u", "tools/test-virtio.py", "--harts", str(harts), "--rounds", str(rounds))
    if n == 9:
        run("python3", "-u", "tools/test-fs.py", "lab8")
        run("python3", "-u", "tools/test-fs.py", "lab9-default")
        run("make", "-s", "check-demo")
        run("make", "-s", "check-plus")
        run("make", "-s", "present")
        if importlib.util.find_spec("yaml"):
            run("make", "-s", "check-spec")
        else:
            print("PyYAML not installed. Optional Lab9 linked syscall check NOT RUN.")
        if all(shutil.which(x) or Path("/usr/sbin", x).is_file()
               for x in ("fsck.fat", "mkfs.fat", "mmd", "mcopy", "mtype")):
            run("python3", "-B", "tools/test-fat.py", "--external")
        else:
            print("Extra FAT tools not installed. External comparison NOT RUN.")
        lastclose.check(src, folder / "fixtures")
    board.check(n, src, out)


def verify(n, output, smoke, uboot):
    out = output / f"lab-{n}"
    out.mkdir()
    entry = {"lab": n, "status": "FAIL"}
    with tempfile.TemporaryDirectory(dir=out) as tmp, (out / "steps.log").open("w") as log:
        work = Path(tmp)
        src = work / "src"
        # The course utilities put sparse disk images in HOME or OSLAB_FS_CACHE.
        # Keep both within this disposable run, never under the original checkout.
        home = work / "home"
        home.mkdir()
        env = dict(HOME=str(home), OSLAB_FS_CACHE=str(work / "images"),
                   PYTHONDONTWRITEBYTECODE="1", PYTHONUNBUFFERED="1", LC_ALL="C.UTF-8")
        saved = {key: os.getenv(key) for key in env}
        try:
            entry["source"] = export(n, src)
            before = manifest(src)
            (out / "SOURCE.sha256").write_text(before)
            os.environ.update(env)
            with redirect_stdout(log):
                tasks(n, src, work, out, smoke, uboot)
            after = manifest(src)
            change = set(after.splitlines()) ^ set(before.splitlines())
            assert not change, f"input changed outside target/: {sorted(change)}"
            if n == 1 and not smoke:
                entry["efi"] = "PASS" if uboot else "BUILD_ONLY"
            entry["status"] = "PASS"
        except Exception:
            traceback.print_exc(file=log)
        finally:
            for key, value in saved.items():
                if value is None:
                    os.environ.pop(key, None)
                else:
                    os.environ[key] = value
            for tree in (src / "target", work / "fixtures"):
                for p in tree.rglob("*"):
                    if p.is_file() and p.suffix in (".log", ".json"):
                        target = out / tree.name / p.relative_to(tree)
                        target.parent.mkdir(parents=True, exist_ok=True)
                        shutil.copyfile(p, target)
    return entry


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("labs", nargs="*", type=int, help="1 through 9, default all")
    parser.add_argument("--boot-only", action="store_true", help="only build, GDB and normal boot")
    parser.add_argument("--out", type=Path, help="new output directory on the Ubuntu filesystem")
    parser.add_argument("--uboot", type=Path, help="also boot Lab1 via a QEMU RV64 S-mode U-Boot ELF")
    args = parser.parse_args()
    labs = args.labs or list(range(1, 10))
    if not __debug__ or any(n not in range(1, 10) for n in labs) or len(labs) != len(set(labs)):
        parser.error("use distinct lab numbers between 1 and 9 and run without -O")
    if args.uboot:
        if args.boot_only or 1 not in labs or not args.uboot.is_file():
            parser.error("--uboot requires a readable firmware file and the full Lab1 test")
        args.uboot = args.uboot.resolve()
    if args.out:
        out = args.out.resolve()
        out.mkdir(parents=True, exist_ok=False)
    else:
        out = Path(tempfile.mkdtemp(prefix="oslab-results-", dir=Path.home()))
    print(f"Results: {out}", flush=True)
    result = {"mode": "boot" if args.boot_only else "full", "labs": []}
    if args.uboot:
        result["uboot_sha256"] = hashlib.sha256(args.uboot.read_bytes()).hexdigest()
    versions = ["make", "riscv64-linux-gnu-gcc", "riscv64-linux-gnu-ld",
                "qemu-system-riscv64", "gdb-multiarch", "python3"]
    result["tools"] = {tool: sp.check_output([tool, "--version"], text=True).splitlines()[0]
                       for tool in versions}
    for n in labs:
        print(f"Lab{n} running ...", flush=True)
        entry = verify(n, out, args.boot_only, args.uboot)
        result["labs"].append(entry)
        (out / "results.json").write_text(json.dumps(result, indent=2) + "\n")
        print(f"Lab{n} {entry['status']}  {out}/lab-{n}/steps.log", flush=True)
    return int(any(item["status"] != "PASS" for item in result["labs"]))


if __name__ == "__main__":
    sys.exit(main())
