"""Checks shared by the interactive QEMU suite and offline console review."""
import hashlib
import json
import re
import zlib


def demo(body):
    assert b"_FAIL" not in body and b"ERROR:" not in body and b"user exception" not in body, body
    checks = (
        rb"fork pages=128 shared=128 extra_user_pages=[1-4]",
        rb"store=1 read_pages=3 copies=4",
        rb"wait balance kernel=0 user=0",
        rb"COW_PASS nested=3 independent=1 last_owner=1 pages_restored=128",
        rb"map bytes=13000 reserved=4 resident=2 zero_tail=1",
        rb"MAP_PASS private=1 split=1 close_unlink=1 same_inode=1",
        rb"cpu q0=1 q1=2 q2=[4-9]\d* runs=[4-9]\d* demotions=2",
        rb"wake level=[012] promotions=[1-9]\d*",
        rb"MLFQ_PASS workers=5 boosts=\d+ restored=1",
        rb"PIPE_PASS records=192 bytes=14016 eof=1 close=1 restored=1",
        rb"IO_PASS writers=2 records=48 bytes=49152 truncate=3 links=2",
        rb"KTHREAD_PASS workers=4 rounds=8 offset=4 child=91 restored=1",
        rb"DEMO_PASS checks=6 user_pages_restored=1",
    )
    pos = 0
    for marker in checks:
        match = list(re.finditer(b"^" + marker + b"$", body, re.M))
        assert len(match) == 1 and match[0].start() >= pos, (marker, body)
        pos = match[0].end()
    assert body.endswith(b"exit 0\n"), body


def first(send, stress):
    demo(send(b"demo", b"DEMO_PASS"))
    observed = send(b"maptest check", b"MAP_POOL_PASS regions=256 rollback=126")
    assert re.findall(rb"user exception: (.+)", observed) == [b"store/AMO page fault"], observed
    assert b"MAP_RO_FAULT_PASS\n" in observed and observed.endswith(b"same_inode=1\nexit 0\n")
    assert b"_FAIL" not in observed
    if stress:
        partial = send(b"ktest check", b"KTHREAD_PARTIAL_PASS")
        assert re.search(rb"children=30 recovered=1\nKTHREAD_PASS .+\nexit 0\n$", partial), partial
        loaded = send(b"schedtest stress", b"MLFQ_PASS workers=22")
        assert re.search(rb"boosts=[1-9]\d* restored=1\nexit 0\n$", loaded), loaded
    snapshot = send(b"ps", b"PID STATE Q TICKS RUNS NAME")
    assert re.search(rb"^1 (?:sleep|ready|run) [012] \d+ \d+ sh$", snapshot, re.M)
    assert re.search(rb"^\d+ run [012] \d+ \d+ ps$", snapshot, re.M)
    assert b"zombie" not in snapshot
    assert send(b"cat abcd.txt|cat|cat|wc", b"13000") == b"0 1 13000\n"
    assert send(b"cat ABCD.txt | grep ZAB | wc", b"5200") == b"0 1 5200\n"
    assert send(b"ls | grep test | wc", b"10 10 76") == b"10 10 76\n"
    expected = b"".join(f"{zlib.crc32(data):08x}  {name}\n".encode()
                        for name, data in [("ABCD.txt", b"ABCDEFGHIJKLMNOPQRSTUVWXYZ"*200),
                                           ("abcd.txt", b"abcdefghijklmnopqrstuvwxyz"*500)])
    assert send(b"crc32 ABCD.txt abcd.txt", expected) == expected + b"exit 0\n"
    send(b"cd notes")
    send(b"pwd >pipeline")
    assert send(b"cat pipeline", b"/notes") == b"/notes\n"
    send(b"echo 'alpha > b|c' > 'detail file'")
    send(b"echo red>>'detail file'")
    assert send(b'cat < "detail file" | grep alpha | wc', b"1 3 12") == b"1 3 12\n"
    send(b"ln 'detail file' alias")
    send(b"echo new>alias")
    send(b"echo append >>alias")
    assert send(b"cat 'detail file'", b"new") == b"new\nappend\n"
    send(b"cat alias | cat >pipeline")
    send(b"rm 'detail file'")
    send(b"rm alias")
    for bad in (b"| ls", b"ls || wc", b"cat <", b"ls |", b"> pipeline",
                b"echo gone >pipeline >overflow", b"ls|cat|cat|cat|wc",
                b"echo erase >pipeline | wc", b"echo 'missing"):
        assert send(bad, b"invalid arguments") == b"ERROR: invalid arguments\n"
    send(b"cat <missing >pipeline", b"redirect failed")
    assert send(b"cat pipeline", b"append") == b"new\nappend\n"
    assert send(b"wc <pipeline", b"2 2 11") == b"2 2 11\n"
    send(b"cd /")
    for _ in range(8):
        assert send(b"echo ok|cat|wc", b"1 1 3") == b"1 1 3\n"
    assert send(b"pwd", b"/") == b"/\n"


def cold(send):
    assert send(b"cat pipeline", b"append") == b"new\nappend\n"
    send(b"echo cold >>pipeline")
    assert send(b"cat pipeline", b"cold") == b"new\nappend\ncold\n"
    assert send(b"wc <pipeline", b"3 3 16") == b"3 3 16\n"
    assert send(b"crc32 pipeline", b"9a09e17d") == b"9a09e17d  pipeline\nexit 0\n"


def control(send):
    eager = send(b"cowtest eager", b"EAGER_PASS nested=3 independent=1 pages_restored=128")
    assert b"shared=0 " in eager and b"store=1 read_pages=3 copies=0" in eager
    assert b"wait balance kernel=0 user=0" in eager and eager.endswith(b"exit 0\n")
    rr = send(b"schedtest rr", b"RR_PASS workers=5 restored=1")
    assert re.search(rb"cpu q0=\d+ q1=0 q2=0 runs=\d+ demotions=0", rr)
    assert b"wake level=0 promotions=0" in rr and rr.endswith(b"exit 0\n")
    for cmd, marker in [(b"pipetest", b"PIPE_PASS"), (b"maptest check", b"MAP_POOL_PASS"),
                        (b"iotest", b"IO_PASS")]:
        result = send(cmd, marker)
        assert result.endswith(b"exit 0\n") and b"_FAIL" not in result


def compare(harts, target, control):
    # The two kernels run identical packed ELFs, not different test versions.
    a = (target / "template.img").read_bytes()
    assert a == (control / "template.img").read_bytes()
    report = dict(harts=harts, template_sha256=hashlib.sha256(a).hexdigest())
    for mode, path in (("cow_mlfq", target), ("eager_rr", control)):
        raw = (path / "first.log").read_bytes()
        nums = re.findall(rb"fork pages=128 shared=(\d+) extra_user_pages=(\d+)", raw)
        assert len(nums) == 1
        shared, extra = map(int, nums[0])
        report[mode] = dict(shared=shared, extra_user_pages=extra,
                            log_sha256=hashlib.sha256(raw).hexdigest())
    assert report["cow_mlfq"]["shared"] == 128 and report["eager_rr"]["shared"] == 0
    delta = report["eager_rr"]["extra_user_pages"] - report["cow_mlfq"]["extra_user_pages"]
    assert delta >= 128
    report.update(saved_user_pages=delta, saved_bytes=delta*4096)
    (target / "comparison.json").write_text(json.dumps(report, indent=2) + "\n")
    print(f"PASS control {harts} harts; matched full user disk; difference {delta} pages")
