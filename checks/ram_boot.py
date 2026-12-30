#!/usr/bin/env python3
"""Optional VF2 v1.3B 4 GiB session. No image means serial preflight only."""
import argparse
import hashlib
import json
import os
from pathlib import Path
import re
import struct
import subprocess as sp
import time
import zlib

import board

PROMPT = b"StarFive # "
DTB = "/dtbs/6.12.5-starfive/starfive/jh7110-starfive-visionfive-2-v1.3b.dtb"
BOOT = "booti 0x40200000 - 0x4a000000"


def require(ok, reason):
    if not ok:
        raise RuntimeError(reason)


def check_layout(text):
    def field(key):
        val, = re.findall(r"^\s*" + re.escape(key) + r"\s*=\s*0x([0-9a-f]+)", text, re.M | re.I)
        return int(val, 16)

    require(field("-> start") == 0x40000000 and field("-> size") == 4 << 30,
            "unexpected DRAM bank")
    require(field("relocaddr") >= 0x50000000 and field("fdt_blob") >= 0x50000000,
            "check firmware addresses")
    reserved = re.findall(r"reserved\[\d+\]\s+\[0x(\w+)-0x(\w+)\]", text)
    require(reserved and field("reserved.cnt") == len(reserved), "incomplete reserved memory map")
    for first, last in reserved:
        lo, hi = int(first, 16), int(last, 16)
        require(lo <= hi and (hi < 0x40200000 or lo >= 0x4a010000), "reserved memory overlap")


def check_image(path):
    require(path.name in ("lab5-selftest.bin", "lab6-selftest.bin", "lab9-plus.bin"),
            "use one of the three supported results binaries")
    meta = json.loads(path.with_name("images.json").read_bytes())[path.stem]
    raw = path.read_bytes()
    require(meta["status"] == "passed" and len(raw) == meta["file_size"] and
            hashlib.sha256(raw).hexdigest() == meta["sha256"] and
            f"{zlib.crc32(raw):08x}" == meta["crc32"], "image/manifest mismatch")
    require(raw[48:60] == b"RISCV\0\0\0RSC\x05" and
            struct.unpack_from("<QQ", raw, 8) == (0x200000, meta["image_size"]) and
            len(raw) <= meta["image_size"] <= 128 << 20, "unexpected RISC-V image")
    if path.name == "lab9-plus.bin":
        require(meta["make"] == ["PLATFORM=vf2", "RAMDISK=1", "TEST=shell", "PLUS=1"],
                "use the RAM disk only")
    return meta


def send_ymodem(port, image):
    # Give sb the actual terminal descriptor, exclusively, for the binary phase.
    fd = port.fileno()
    blocking = os.get_blocking(fd)
    try:
        os.set_blocking(fd, True)
        sp.run(["sb", "--ymodem", "-q", "-b", "-k", str(image.resolve())],
               stdout=fd, stdin=fd, timeout=300, check=True)
    finally:
        os.set_blocking(fd, blocking)


class Session:
    def __init__(self, port, log):
        self.port, self.log = port, log
        self.pending = b""

    def expect(self, end, timeout=15, exact=False):
        deadline = time.monotonic() + timeout
        while end not in self.pending:
            if time.monotonic() >= deadline or any(msg in self.pending for msg in
                    (b"BOOT fail", b"login:", b"panic!", b"_FAIL", b"Bad Linux")):
                raise RuntimeError(f"stopped waiting for {end!r}, review the raw log")
            chunk = self.port.read(1 if exact else max(1, self.port.in_waiting))
            if chunk:
                self.log.write(chunk)
                self.log.flush()
                self.pending += chunk
        pos = self.pending.index(end) + len(end)
        result, self.pending = self.pending[:pos], self.pending[pos:]
        return result.decode(errors="replace").replace("\r", "")

    def line(self, command, end=PROMPT, timeout=15):
        self.port.write(command.encode() + b"\r")
        return self.expect(end, timeout)

    def preflight(self, resume):
        if not resume:
            print("Waiting for the cold boot. Connect the board power now.", flush=True)
            boot = self.expect(b"Hit any key to stop autoboot", 180)
            require("U-Boot 2021.10" in boot and "StarFive VisionFive V2" in boot,
                    "unexpected firmware or board")
            self.port.write(b" ")
        else:
            self.port.write(b"\r")
        self.expect(PROMPT)
        require("U-Boot 2021.10" in self.line("version"), "unexpected U-Boot version")
        check_layout(self.line("bdinfo"))
        require("ymodem" in self.line("help loady").lower(), "no YMODEM loady")
        require("booti -" in self.line("help booti"), "no booti")
        require("1 (SD)" in self.line("mmc list"), "SD card identity")
        require(re.search(r'^\s*3\s+0x00004000\s+0x00035fff\s+"EFI System"',
                          self.line("part list mmc 1"), re.M), "check the existing TF card layout")
        require("fdtfile=starfive/" + Path(DTB).name in self.line("printenv fdtfile"),
                "device tree changed")
        require(Path(DTB).name in self.line("ls mmc 1:3 " + DTB.rsplit("/", 1)[0] + "/"),
                "device tree missing")
        print("Preflight OK. Board matches the recorded VF2 and TF card.", flush=True)

    def upload(self, path, meta):
        self.port.write(b"loady 0x40200000\r")
        ready = self.expect(b"115200 bps...", exact=True)
        require("(ymodem)" in ready.lower() and "0x40200000" in ready, "check loady target")
        print(f"Sending {path.name} to RAM, {meta['file_size']} bytes", flush=True)
        send_ymodem(self.port, path)
        # sb may have consumed the first prompt. Synchronize with an echo.
        size_var = b"course_size=${filesize}"
        self.port.write(b"echo " + size_var + b"\r")
        self.expect(size_var)
        size = self.expect(PROMPT)
        require(re.search(r"^course_size=0*" + f"{meta['file_size']:x}" + r"$", size, re.M | re.I),
                "YMODEM length mismatch")
        self.crc(0x40200000, meta["file_size"], meta["crc32"])
        require(re.search(r"^58144 bytes read\b", self.line("load mmc 1:3 0x4a000000 " + DTB), re.M),
                "unexpected DTB length")
        self.crc(0x4a000000, 58144, "4d9b2678")
        require("error" not in self.line("fdt addr 0x4a000000").lower(), "bad FDT")
        require("d00dfeed" in self.line("fdt header").lower(), "bad FDT header")
        # This setting lives only until power off. Never save the environment.
        self.line("setenv fdt_high 0xffffffffffffffff")
        require("fdt_high=0xffffffffffffffff" in self.line("printenv fdt_high"), "fdt_high")
        self.port.write(BOOT.encode() + b"\r")

    def crc(self, start, length, expected):
        text = self.line(f"crc32 0x{start:x} {length:x}").lower()
        require(f"crc32 for {start:x} ... {start+length-1:x} ==> {expected}" in text,
                "RAM CRC mismatch")

    def observe(self, lab):
        if lab == "lab9":
            prompt = b"oslab$ "
            self.expect(prompt, 60)
            for command in ("demo", "cat abcd.txt|cat|cat|wc", "cat /fat/docs/note.txt|wc",
                            "crc32 /fat/docs/chain.txt", "/fat/ps.elf"):
                text = self.line(command, prompt, 90)
                require("_FAIL" not in text and "ERROR:" not in text, "review command output")
                print(text, flush=True)
        else:
            output = self.expect(b"TIMER_SELFTEST_PASS", 60)
            if lab.upper()+"_PASS" not in output:
                self.expect((lab.upper()+"_PASS").encode(), 60)
            self.port.write(b"A")
            self.expect(b"UART_SELFTEST_PASS irq=32 hart=")
            self.expect(b"\n")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--port", required=True, help="/dev/ttyUSB0 on the original Ubuntu VM")
    parser.add_argument("--out", required=True, type=Path, help="new private file for raw serial text")
    parser.add_argument("--image", type=Path, help="explicitly transfer this image to RAM and boot it")
    parser.add_argument("--resume", action="store_true", help="already stopped at the StarFive prompt")
    args = parser.parse_args()
    if not __debug__ or not re.fullmatch(r"/dev/tty(USB|ACM)\d+", args.port):
        parser.error("use the selected USB UART and run Python without -O")
    import serial
    meta = check_image(args.image) if args.image else None
    require(sp.run(["fuser", "-s", args.port]).returncode == 1, "port busy")
    with serial.Serial(args.port, 115200, timeout=.1, write_timeout=3, exclusive=True) as port:
        with args.out.open("xb") as log:
            session = Session(port, log)
            session.preflight(args.resume)
            if not args.image:
                return
            session.upload(args.image, meta)
            lab = args.image.stem.split("-")[0]
            session.observe(lab)
    text = args.out.read_text(errors="replace")
    crc = meta["crc32"]
    result = (board.serial_plus(text, crc, meta["file_size"]) if lab == "lab9"
              else board.serial(text, lab, crc))
    print(json.dumps(result, indent=2))
    print("VF2_VERIFIED", lab, args.out, flush=True)


if __name__ == "__main__":
    main()
