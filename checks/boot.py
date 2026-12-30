"""Boot the normal kernel using the command emitted by its own Makefile."""
import re
import shlex
import socket
import subprocess as sp
import time


def check(lab, src, out):
    # Use a fresh regular file on Linux for each VirtIO smoke test.
    if lab >= 7:
        sp.run(["make", "-s", "-j4", "disk"], cwd=src, check=True)
    cmd = sp.check_output(["make", "-s", "-n", "run"], cwd=src, text=True)
    args = shlex.split(cmd.strip().splitlines()[-1])
    assert args[0] == "qemu-system-riscv64" and args[args.index("-smp") + 1] == "2"
    elf = src / args[args.index("-kernel") + 1]
    entry = int.from_bytes(elf.read_bytes()[24:32], "little")
    assert entry == (0x80000000 if lab == 1 else 0x80200000)
    symbols = sp.check_output(["riscv64-linux-gnu-nm", elf], text=True)
    main = int(re.search(r"^(\w+) [Tt] main$", symbols, re.M)[1], 16)
    with socket.socket() as sock:
        sock.bind(("127.0.0.1", 0))
        address = "127.0.0.1:%d" % sock.getsockname()[1]
    args += ["-S", "-gdb", "tcp:" + address]
    log = out / "boot.log"
    with log.open("wb") as fd, sp.Popen(args, cwd=src, stdin=sp.PIPE, stdout=fd,
                                        stderr=sp.STDOUT) as vm:
        try:
            debugger = ["gdb-multiarch", "-q", "-nx", "-batch", str(elf),
                        "-ex", "set auto-load off", "-ex", "set tcp auto-retry on",
                        "-ex", f"target remote {address}", "-ex", "hbreak *main",
                        "-ex", "continue", "-ex", r'printf "ENTRY_PC=%lx\n",$pc',
                        "-ex", "delete breakpoints", "-ex", "detach"]
            debug = out / "gdb.log"
            with debug.open("wb") as channel:
                sp.run(debugger, stdout=channel, stderr=sp.STDOUT, timeout=35, check=True)
            assert f"ENTRY_PC={main:x}" in debug.read_text(), debug

            done = {1: b"is booting!", 2: b"is booting with OpenSBI!",
                    3: b"UART\n", 4: b"proczero: hello world!",
                    5: b"Lab5: syscall/copy ready", 6: b"parent: child exit status=1234",
                    7: b"LAB7_PASS", 8: b"LAB8_USER_READY", 9: b"LAB9_PASS"}[lab]
            dialog = ()
            if lab == 3:
                dialog = ((b"", b"UART\n"),)
            elif lab == 9:
                # Avoid echoing later lines over the running course program.
                dialog = ((b"INPUT: \0", b"hello\n"), (b"Q1: ", b"Hello\n"),
                          (b"Q2: ", b"Guess who I am\n"), (b"Q3: ", b"How many free memory left\n"),
                          (b"Q4: ", b"Good job\n"))
            deadline = time.monotonic() + 100
            while time.monotonic() < deadline and vm.poll() is None:
                data = log.read_bytes().replace(b"\r", b"")
                if b"panic" in data or b"_FAIL" in data:
                    break
                if data.count(b"is booting") == 2:
                    if dialog and dialog[0][0] in data:
                        if lab == 3:
                            time.sleep(.1)
                        vm.stdin.write(dialog[0][1])
                        vm.stdin.flush()
                        dialog = dialog[1:]
                    if done in data and (lab != 4 or data.count(done) == 2):
                        time.sleep(.25)
                        break
                time.sleep(.05)
        finally:
            if vm.poll() is None:
                vm.terminate()
            vm.wait(timeout=5)
    data = log.read_bytes().replace(b"\r", b"")
    assert sorted(re.findall(rb"cpu (\d+) is booting", data)) == [b"0", b"1"], log
    assert done in data and b"panic" not in data and b"_FAIL" not in data, log
    if lab == 4:
        assert data.count(done) == 2, log
    if lab == 9:
        assert not dialog and b"OUTPUT: \0hello\nERROR: hello\n" in data, log
        assert all(b"COURSE_TEST_%d_PASS" % i in data for i in range(1, 5)), log
    print(f"PASS Lab{lab} default, GDB main=0x{main:x}, two harts, {done!r}", flush=True)
