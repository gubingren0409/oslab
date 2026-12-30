"""Boot the real EFI application via QEMU, OpenSBI and U-Boot. No host block devices."""
from pathlib import Path
import argparse
import re
import subprocess as sp
import tempfile
import time


def boot(uboot, disk, memory, log):
    args = ["qemu-system-riscv64", "-machine", "virt", "-bios", "default", "-kernel",
            uboot, "-smp", "1", "-m", f"{memory}M", "-nographic", "-nic", "none",
            "-drive", f"if=none,id=esp,file={disk},format=raw,snapshot=on",
            "-device", "virtio-blk-device,drive=esp"]
    with log.open("wb") as fd, sp.Popen(args, stdout=fd, stderr=sp.STDOUT, stdin=sp.PIPE) as vm:
        offset = 0

        def until(token):
            nonlocal offset
            deadline = time.monotonic() + 15
            while time.monotonic() < deadline:
                data = log.read_bytes()[offset:]
                if token in data:
                    offset += data.index(token) + len(token)
                    return
                if vm.poll() is not None:
                    break
                time.sleep(.015)
            raise RuntimeError((token, log, data[-400:]))

        try:
            until(b"Hit any key to stop autoboot")
            for cmd in (b"", b"virtio scan", b"fatload virtio 0:1 84000000 EFI/BOOT/BOOTRISCV64.EFI"):
                vm.stdin.write(cmd + b"\r")
                vm.stdin.flush()
                until(b"=> ")
            vm.stdin.write(b"bootefi 84000000 $fdtcontroladdr\r")
            vm.stdin.flush()
            until(b"ECNU EFI: kernel loaded")
            until(b"UEFI_KERNEL_PASS")
            until(b"cpu 0 is booting!")
        finally:
            if vm.poll() is None:
                vm.terminate()
            vm.wait(timeout=5)
    data = log.read_bytes().replace(b"\r", b"")
    assert b"Booting /EFI" in data and b"BOOTRISCV64.EFI" in data
    assert re.search(rb"UEFI_KERNEL_PASS map_entries=[1-9]\d*\n", data)
    assert data.count(b"cpu 0 is booting!") == 1 and b"panic" not in data
    assert (f"DTB cpu_nodes=1 ram=0x0000000080000000 size={memory}MiB "
            "uart=0x0000000010000000").encode() in data
    print(f"PASS UEFI, harts=1, memory={memory}MiB, {log}")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("uboot", type=Path)
    parser.add_argument("efi", type=Path)
    args = parser.parse_args()
    if not __debug__ or not args.uboot.is_file():
        parser.error("provide a QEMU RV64 S-mode U-Boot ELF and run without -O")

    # A temporary 16 MiB GPT image with an 8 MiB FAT partition at LBA 2048.
    with tempfile.TemporaryDirectory(dir=args.efi.parent) as tmp:
        disk = Path(tmp) / "esp.img"
        with disk.open("xb") as f:
            f.truncate(16 << 20)
        sp.run(["sgdisk", "-n", "1:2048:+8M", "-t", "1:ef00", disk],
               stdout=sp.PIPE, check=True)
        image = ["-i", f"{disk}@@1048576"]
        for tool, opts in [("mformat", ["-T", "16384", "-H", "2048", "::"]),
                           ("mmd", ["::EFI", "::EFI/BOOT"]),
                           ("mcopy", [args.efi, "::EFI/BOOT/BOOTRISCV64.EFI"])]:
            sp.run([tool, *image, *opts], check=True)
        for mb in (128, 192):
            boot(args.uboot, disk, mb, args.efi.with_name(f"uefi-{mb}.log"))


if __name__ == "__main__":
    main()
