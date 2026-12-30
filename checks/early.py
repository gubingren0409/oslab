"""Lab1–4 tests. Only change throwaway copies under the test output directory."""
from pathlib import Path
import re
import shutil
import subprocess
import time

FIXTURES = Path(__file__).resolve().parent


def replace(p, before, after):
    text = p.read_text()
    if text.count(before) != 1:
        raise ValueError(f'{p}: expected one {before!r}')
    p.write_text(text.replace(before, after))


def check(n, source, output):
    def sample(name):
        dest = output / name
        shutil.copytree(source, dest, ignore=shutil.ignore_patterns('.git', 'target'))
        return dest

    def run(folder, marker, uart=False, panic=False, options=(), harts=2, memory=None):
        subprocess.run(['make', '-s', '-j4', 'build', *options], cwd=folder, check=True)
        target = subprocess.check_output(["make", "-s", "print-target", *options], cwd=folder, text=True).strip()
        elf = target + "/kernel/kernel-qemu.elf"
        entry = int.from_bytes((folder / elf).read_bytes()[24:32], 'little')
        assert entry == (0x80000000 if n == 1 else 0x80200000)
        command = ['qemu-system-riscv64', '-machine', 'virt', '-bios',
                   'none' if n == 1 else 'default', '-kernel', elf, '-m',
                   memory or ('128M' if n == 1 else '130M'), '-smp', str(harts), '-nographic']
        log = output / (folder.name + '.log')
        with log.open('wb') as fd:
            child = subprocess.Popen(command, cwd=folder, stdin=subprocess.PIPE,
                                     stdout=fd, stderr=subprocess.STDOUT)
            sent = False
            start = time.monotonic()
            try:
                while child.poll() is None and time.monotonic() - start < 40:
                    text = log.read_bytes()
                    if uart and not sent and text.count(b'is booting') == 2 and (
                            n == 3 or text.count(b'proczero: hello world!') == 2):
                        time.sleep(.02)
                        child.stdin.write(b'ab\x7fc\rXYZ\x08!\n')
                        child.stdin.flush()
                        sent = True
                    if (marker in text and (not uart or b'XYZ' in text)) or (
                            not panic and b'panic' in text):
                        time.sleep(.2)
                        break
                    time.sleep(.01)
            finally:
                if child.poll() is None:
                    child.terminate()
                child.wait(timeout=5)
                child.stdin.close()
        data = log.read_bytes().replace(b'\r\n', b'\n')
        assert marker in data and (b'panic' in data) == panic, log
        if uart:
            assert b'ab\b \bc\nXYZ\b \b!\n' in data, log
        return data

    if not __debug__:
        raise SystemExit("run without -O")
    normal = sample('default')
    boot = b'is booting!' if n == 1 else b'is booting with OpenSBI!'
    expected = boot if n <= 2 else (b'XYZ' if n == 3 else b'proczero: hello world!')
    data = run(normal, expected, uart=n >= 3)
    for hart in (0, 1):
        assert data.count(b'cpu %d ' % hart + boot) == 1
    if n == 4:
        assert data.count(b'proczero: hello world!') == 2
    print(f'Lab{n} default: dual boot verified, UART={n >= 3}', flush=True)

    if n in (2, 3):
        d = sample("kernel-map")
        kvm = d / 'src/kernel/mem/kvm.c'
        with kvm.open("a") as f:
            f.write("\n" + (FIXTURES / "kvm.h").read_text())
        replace(d / 'src/kernel/main.c', '        kvm_init();',
                '        extern void check_kernel_map(void); kvm_init(); check_kernel_map();')
        data = run(d, b'KVM_MAP_PASS identity=8 absent=5')
        print("KVM: UART, PLIC, kernel RX/RW, allocator and unmapped ranges verified")
        for case, args, reason in [
            ("write-only", "0, PGSIZE, PTE_W", "write requires read"),
            ("high-pa", "1ul << 56, PGSIZE, PTE_R", "pa out of Sv39 range"),
            ("pa-cross", "(1ul << 56) - PGSIZE, PGSIZE + 1, PTE_R", "pa out of Sv39 range"),
        ]:
            d = sample(case)
            init = "    memset(kernel_pgtbl, 0, PGSIZE);"
            replace(d / "src/kernel/mem/kvm.c", init,
                    init + f"\n    vm_mappages(kernel_pgtbl, 0, {args});")
            run(d, b"panic! vm_mappages: " + reason.encode(), panic=True)
        print("Sv39: W-only, high PA and range crossing all rejected")

    if n == 1:
        for count, mb in [(1, 96), (2, 128), (2, 192)]:
            d = sample(f'dtb-{count}-{mb}')
            info = f'DTB cpu_nodes={count} ram=0x0000000080000000 size={mb}MiB uart=0x0000000010000000'
            data = run(d, b'is booting!', options=('DTB=1',), harts=count, memory=f'{mb}M')
            assert info.encode() in data and data.count(boot) == count, data
            print(info)
        d = sample('parallel')
        main = d / 'src/kernel/main.c'
        replace(main, 'void main(void)', (FIXTURES / 'lab1.h').read_text() + '\nvoid main(void)')
        replace(main, '    while (1)', '    parallel(cpuid);\n    while (1)')
        data = run(d, b'LAB1_LOCK_PASS')
        assert b'FORMAT -2147483648 2a 0x0000000000001234 Z ok %' in data
        for h in (0, 1):
            assert data.count(b'Hello world from hart %d\n' % h) == 1
            for i in range(16):
                assert data.count(b'LINE %d:%d ABCDEFGHIJKLMNOPQRSTUVWXYZ\n' % (h, i)) == 1
        values = re.search(rb'split=(\d+) locked=(\d+)', data)
        assert values and int(values[2]) == 2000000
        print(values[0].decode(), '32 intact lines')
        d = sample('no-print-lock')
        printer = d / 'src/kernel/lib/print.c'
        for op in ("acquire", "release"):
            replace(printer, f"    spinlock_{op}(&print_lk);", "")
        replace(d / "src/kernel/main.c", "    while (1)", r"""
    static unsigned reached;
    for (int i=0; i<32; i++) {
        __atomic_add_fetch(&reached, 1, __ATOMIC_SEQ_CST);
        while (__atomic_load_n(&reached, __ATOMIC_SEQ_CST) < 2*(i+1))
            ;
        printf("RAW %d:%d ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789\n", cpuid, i);
    }
    if (__atomic_add_fetch(&reached, 1, __ATOMIC_SEQ_CST) == 66)
        printf("RAW_DONE\n");
    while (1)""")
        data = run(d, b'RAW_DONE')
        intact = sum(data.count(b'RAW %d:%d ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789\n' % (h,i))
                     for h in (0,1) for i in range(32))
        # Scheduling can serialize every print. Record the observation unconditionally.
        print(f'No printf lock: {intact}/64 intact records')
    elif n == 2:
        for count in (1, 2):
            marker = f'BUDDY_PASS harts={count} rounds={256*count} recovered=512'
            data = run(sample(f'buddy-{count}'), marker.encode(),
                       options=('BUDDY=1', f'CPUNUM={count}'), harts=count)
            assert b'BUDDY_SERIAL_PASS pages=512 isolated=256 merged=512' in data
            for flag in ('LARGE_PAGE_PASS bytes=2097152 lower_tables=1->2 leaves=512 hole=256 remapped=257',
                         'HEAP_SERIAL_PASS slots64=63 objects1024=1536 exhausted=1',
                         f'HEAP_PASS harts={count} allocations={1280*count} recovered=512'):
                assert data.count(flag.encode()) == 1, flag
                print(flag)
            assert data.count(boot) == count
            print(marker)
        d = sample('pages')
        main = d / 'src/kernel/main.c'
        # Keep HSM startup, defer paging so both harts can test the entire kernel pool.
        replace(main, '        kvm_init();', '')
        main.write_text('extern void parallel_pages(void);\n' +
                        main.read_text().replace('        kvm_inithart();', ''))
        replace(main, '    while (1)', '    parallel_pages();\n    while (1)')
        with (d / 'src/kernel/mem/pmem.c').open('a') as f:
            f.write('\n' + (FIXTURES / 'lab2.h').read_text())
        data = run(d, b'test_mapping_and_unmapping passed!')
        assert b'KERNEL_POOL restored=1024' in data and b'test_case_2 passed!' in data
        assert b'LAB2_STRUCTURE_PASS' in data and b'level-2 pgtbl' in data
        for name, region in [('kernel', 'true'), ('user', 'false')]:
            d = sample('oom-' + name)
            replace(d / 'src/kernel/main.c', '        kvm_init();',
                    f'        for (;;) pmem_alloc({region});')
            run(d, b'panic! pmem_alloc: out of memory', panic=True)
        d = sample("double-free")
        replace(d / "src/kernel/main.c", "        kvm_init();",
                "        uint64 a=(uint64)pmem_alloc(true); pmem_free(a,true); pmem_free(a,true);")
        run(d, b'panic! pmem_free: duplicate free', panic=True)
        print('1024 kernel pages, 10 user pages, zero fill, Sv39, both expected OOM panics')
    else:
        spans = []
        for interval in ([500000, 2000000] if n == 3 else [1000000]):
            d = sample('clock-' + str(interval))
            trap = d / 'src/kernel/trap'
            replace(trap / 'type.h', '#define INTERVAL 1000000', f'#define INTERVAL {interval}')
            # Measure guest time between eight re-arms, not wall time or boot time.
            target = trap / ('trap_kernel.c' if n == 3 else 'trap_user.c')
            if n == 3:
                anchor = '        timer_update();'
            else:
                anchor = '            timer_interrupt_handler();'
            replace(target, anchor, '{\n' + anchor + r'''
        static uint64 begin;
        uint64 ticks = timer_get_ticks();
        if (ticks == 1) begin = r_time();
        if (ticks <= 9) printf("TICK %d\n", (int)ticks);
        if (ticks == 9) printf("ELAPSED %d DONE\n", (int)(r_time() - begin));
    }''')
            data = run(d, b' DONE\n')
            ticks = [int(x) for x in re.findall(rb'TICK (\d+)', data)]
            assert ticks == list(range(1, 10)), ticks
            span = int(re.search(rb'ELAPSED (\d+) DONE', data)[1])
            assert span >= 7 * interval
            spans.append(span)
            print('clock', interval, 'elapsed', span)
        if n == 3:
            assert spans[1] > 2 * spans[0]
            d = sample("kernel-fault")
            replace(d / "src/kernel/main.c", "    while (1)",
                    '    if (hartid == 0) asm volatile("ld zero, 0(zero)");\n    while (1)')
            data = run(d, b'panic! trap_kernel_handler', panic=True)
            assert b'unexpected exception: Load page fault' in data
            assert b'scause = 0x000000000000000d' in data and b'stval = 0x0000000000000000' in data
            print("S-mode load fault at zero, scause=13")
        else:
            d = sample("memory-rollback")
            replace(d / "src/kernel/main.c", "        kvm_init();",
                    "        extern void test_rollback(void); test_rollback(); kvm_init();")
            with (d / 'src/kernel/mem/pmem.c').open('a') as f:
                f.write('\n' + (FIXTURES / 'lab4-memory.h').read_text())
            data = run(d, b"proczero: hello world!")
            assert b"LAB4_ROLLBACK_PASS pool=1024" in data
            assert data.count(b"proczero: hello world!") == 2
            print("page-table rollback, reserved slot, duplicate mapping, full pool restored")
            d = sample('user-fault')
            shutil.copyfile(FIXTURES / 'lab4.c', d / 'src/user/initcode.c')
            data = run(d, b'stval = 0x0000000000000000')
            assert data.count(b'proczero: hello world!') == 2
            assert data.count(b'user exception: load page fault') == 1
            print('two ecall results, unknown syscall -1 and one expected null-page fault')
    print(f'LAB{n}_CHECK_PASS', flush=True)
