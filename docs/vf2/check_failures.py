"""Negative controls, in memory only. Does not use a serial port."""
from pathlib import Path
from verify_board import verify,CASES,here,check_repeats,repeat_inputs

def reject(case,raw,label):
    try:
        verify(case,raw)
    except (ValueError,RuntimeError,AssertionError):
        print("REJECT",case,label)
        return
    raise AssertionError("accepted: "+case+" "+label)

def main():
    for name in CASES:
        raw=(here/(name+".txt")).read_bytes()
        detail=verify(name,raw)
        def replace(src,dst,label):
            assert raw.count(src)>0
            reject(name,raw.replace(src,dst,1),label)
        replace(b"==> "+detail["crc32"].encode(),b"==> 00000000","wrong binary CRC")
        replace(b"4d9b2678",b"4d9b2679","wrong DTB CRC")
        replace(b"course_size=",b"unexpected_size=","missing transferred size")
        replace(b"StarFive # booti",b"StarFive # saveenv\r\nStarFive # booti","extra command")
        replace(b"cpu 3 is booting",b"cpu 4 is booting","missing hart")
        if name!="plus":
            replace(b"UART_SELFTEST_PASS irq=32",b"UART_SELFTEST_PASS irq=33","wrong IRQ")
            replace(b"TIMER_HART_PASS hart=2",b"TIMER_HART_PASS hart=1","duplicate timer")
        if name=="lab6":
            replace(b"LAB6_SLEEP_WAKE",b"LAB6_OTHER","missing wakeup")
            replace(b"pid = 3, scause",b"pid = 1, scause","wrong faulting process")
        if name=="plus":
            replace(b"shared=128",b"shared=0","no COW sharing")
            replace(b"0 1 13000",b"0 1 1300","short pipeline output")
            replace(b"120f2c9a",b"120f2c9b","bad FAT data")
            replace(b"DEMO_PASS",b"DEMO_FAIL","failed aggregate")
        verify(name,raw)
    for index,a,b,reason in [(1,b"3 9 53",b"3 9 52","short report"),
                             (1,b"complete\noslab",b"altered\noslab","wrong appended contents"),
                             (2,b"workers=22",b"workers=21","missing worker"),
                             (2,b"user=31046",b"user=31045","lost user page"),
                             (2,b"kernel=818",b"kernel=817","continued kernel page loss")]:
        raw=repeat_inputs()
        assert a in raw[index]
        raw[index]=raw[index].replace(a,b,1)
        try:
            check_repeats(raw)
        except (ValueError,AssertionError):
            print("REJECT",reason)
            continue
        raise AssertionError(reason)
    print("BOARD_NEGATIVE_CHECKS_PASS")

if __name__=="__main__":
    if not __debug__:raise SystemExit("run without -O")
    main()
