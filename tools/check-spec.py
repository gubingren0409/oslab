#!/usr/bin/env python3
"""Compare Lab9 specifications to source ownership, user headers and linked RV64 tables."""
from pathlib import Path
import hashlib
import json
import re
import struct
import subprocess as sp

import yaml

ROOT = Path(__file__).resolve().parents[1]


def read_spec(name):
    return yaml.safe_load((ROOT / 'spec' / name).read_bytes())


def ownership():
    owners = {}
    for path in sorted((ROOT / 'spec/modules').glob('*.yaml')):
        for name in read_spec('modules/' + path.name)['owns']:
            assert (ROOT / name).is_file() and name not in owners, (path, name)
            owners[name] = path.stem
    for name in read_spec('patches/lab9.yaml')['changes']:
        assert read_spec(name)['module']
    compiled = sorted(p.relative_to(ROOT).as_posix() for p in (ROOT / 'src').rglob('*')
                      if p.suffix in ('.c', '.S'))
    assert all(name in owners for name in compiled), set(compiled) - owners.keys()
    return {name: owners[name] for name in compiled}


def output(*args):
    return sp.check_output(args, cwd=ROOT, text=True).strip()


def linked_table(elf, services):
    symbols = {}
    for line in output('riscv64-linux-gnu-nm', '--defined-only', '-S', elf).splitlines():
        fields = line.split()
        if len(fields) == 4:
            symbols[fields[3]] = (int(fields[0], 16), int(fields[1], 16))
    base, length = symbols['syscalls']
    assert length == 8 * (max(services) + 1), (elf, length)
    raw = elf.read_bytes()
    assert raw[:6] == b'\x7fELF\x02\x01' and struct.unpack_from('<H', raw, 18)[0] == 243
    start, = struct.unpack_from('<Q', raw, 32)
    size, count = struct.unpack_from('<HH', raw, 54)
    # Translate the virtual address of the table through its PT_LOAD segment.
    for i in range(count):
        kind, _, offset, va, _, total = struct.unpack_from('<II4Q', raw, start + size * i)
        if kind == 1 and va <= base and base + length <= va + total:
            slots = struct.unpack_from(f'<{length // 8}Q', raw, offset + base - va)
            break
    else:
        raise AssertionError(f'{elf}: syscall table outside loadable segments')
    for i, address in enumerate(slots):
        expected = symbols[services[i]][0] if i in services else 0
        assert address == expected, (elf, i, services.get(i), hex(address), hex(expected))
    return dict(elf_sha256=hashlib.sha256(raw).hexdigest(), base=hex(base),
                slots=[hex(p) for p in slots], handlers=services,
                symbols={name: hex(symbols[name][0]) for name in services.values()})


def check(abi, platform, flags, plus=False, legacy=False, selftest=False):
    user = dict(enumerate(abi['course'], 1))
    defines = []
    if plus:
        user.update(enumerate(abi['plus'], 23))
        defines.append('-DOSLAB_PLUS')
    if legacy:
        user.update(enumerate(abi['legacy'], 61))
        defines.append('-DOSLAB_LEGACY_TEST')
    macros = output('riscv64-linux-gnu-gcc', '-E', '-dM', '-x', 'c', *defines, 'src/user/syscall_num.h')
    actual = re.findall(r'^#define SYS_(\w+)\s+(\d+)$', macros, re.M)
    assert len(user) == len(actual) and user == {int(i): name for name, i in actual}
    services = {i: 'sys_' + name for i, name in user.items()}
    if selftest:
        services[63] = 'memory_sleeplock_test'
    options = [f'PLATFORM={platform}', f'PLUS={int(plus)}', f'SELFTEST={int(selftest)}', *flags]
    sp.run(['make', '-s', '-j4', 'build', *options], check=True, cwd=ROOT)
    target = output('make', '-s', 'print-target', *options)
    record = linked_table(ROOT / target / 'kernel' / f'kernel-{platform}.elf', services)
    print('LINKED_ABI_PASS', target, 'active', len(services), 'slots', len(record['slots']))
    return target, record


def main():
    owners = ownership()
    abi = read_spec('modules/syscall.yaml')['abi']
    assert [len(abi[k]) for k in ('course', 'plus', 'legacy')] == [22, 7, 2]
    harts = read_spec('design.yaml')['machine']['harts']
    for plus, key in ((0, 'allowed'), (1, 'plus_allowed')):
        for n in (1, 2, 3, 4):
            run = sp.run(['make', '-s', 'print-target', 'PLATFORM=qemu', f'PLUS={plus}', f'CPUNUM={n}'],
                         cwd=ROOT, capture_output=True)
            assert (not run.returncode) == (n in harts[key]), (key, n)
            if run.returncode:
                assert b'Lab9 supports CPUNUM' in run.stderr
    ram = ['RAMDISK=1', 'TEST=shell']
    images = dict([
        check(abi, 'qemu', []),
        check(abi, 'qemu', ['TEST=lab6'], legacy=True),
        check(abi, 'qemu', ram, plus=True),
        check(abi, 'qemu', ram, plus=True, selftest=True),
        check(abi, 'vf2', ram, plus=True),
    ])
    assert len(images) == 5
    path = ROOT / 'target/spec/slots.json'
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_text(json.dumps(dict(owners=owners, images=images), indent=2) + '\n')
    print(f'LAB9_SPEC_PASS sources={len(owners)} images={len(images)} harts=8')


if __name__ == '__main__':
    if not __debug__:
        raise SystemExit('run without -O')
    main()
