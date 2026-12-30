"""Force an adverse close interleaving only in a disposable Lab9 test build."""
from pathlib import Path
import runpy
import shutil
import subprocess


def check(src, out):
    out.mkdir()
    tmp = out / "close-test"
    shutil.copytree(src, tmp, ignore=shutil.ignore_patterns(".git", "target", "__pycache__"))
    ip = tmp / "src/kernel/fs/inode.c"
    code = ip.read_text()
    start = code.index("void inode_put(")
    end = code.index("\n}", start)
    body = code[start:end]
    before = "    spinlock_acquire(&cache_lock);\n"
    after = "    inode_unlock(ip);"
    assert before in body and body.count(after) == 1
    body = body.replace(before, before + "    bool delay = ip->ref == 2 && !ip->disk_info.nlink;\n", 1)
    body = body.replace(after, after + """
    if (delay) {
        extern void timer_wait(uint64);
        printf("CLOSE_DELAY\\n");
        timer_wait(5);
    }""")
    ip.write_text(code[:start] + body + code[end:])

    run = runpy.run_path(str(tmp / "tools/test-fs.py"))["run"]
    for n in (1, 2):
        options = ["TEST=lab9_fs_stress", f"CPUNUM={n}", "NBUFFER=8"]
        try:
            text, image = run("lab9_fs_stress", "LAB9_FS_PASS", n, buffers=8, timeout=90)
            assert "LAB9_LAST_CLOSE_PASS rounds=8" in text and text.count("CLOSE_DELAY") == 8, text

        finally:
            path = subprocess.check_output(["make", "-s", "print-target", *options], cwd=tmp, text=True)
            log = tmp / path.strip() / "test.log"
            if log.exists():
                shutil.copyfile(log, out / f"close-{n}.log")
        audit = subprocess.check_output(["python3", "tools/check-fs-image.py", str(image),
                                         "--program-dir", str(log.parent / "user"), "--fsprobe-only"], cwd=tmp)
        (out / f"close-{n}.json").write_bytes(audit)
        print(f"PASS Lab9 delayed close, harts={n}, 8 interleavings + image audit")
    shutil.rmtree(tmp)  # only the copy made above
