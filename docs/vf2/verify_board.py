#!/usr/bin/env python3
"""Verify captured VF2 output, optionally rebuilding all three images from this clone."""
from pathlib import Path
import argparse,hashlib,json,re,sys,tempfile,zlib

here=Path(__file__).resolve().parent
course=here.parents[1]
sys.dont_write_bytecode=True
sys.path.insert(0,str(course/"checks"))
import board,ram_boot

CASES={"lab5":(5,"lab5-selftest"),"lab6":(6,"lab6-selftest"),"plus":(9,"lab9-plus")}
def sha(raw):
    return hashlib.sha256(raw).hexdigest()

def verify(case,raw,images=None):
    n,stem=CASES[case]
    filename=stem+".bin"
    source_sha,crc,size=json.loads((here/"rebuild.json").read_bytes())[stem]
    if images is not None:
        content=images[case]
        assert (sha(content),f"{zlib.crc32(content):08x}",len(content))==(source_sha,crc,size),stem
    text=raw.decode("utf8").replace("\r","")
    assert text.count("StarFive # loady 0x40200000\n")==1
    end=0x40200000+size-1
    assert re.findall(r"^course_size=([0-9a-fA-F]+)$",text,re.M)==[f"{size:x}"]
    sizes=re.findall(r"Total Size\s*=\s*0x([a-fA-F0-9]+)\s*=\s*(\d+) Bytes",text)
    assert len(sizes)==1 and int(sizes[0][0],16)==int(sizes[0][1])==size
    commands=[row[11:] for row in text.splitlines() if row.startswith("StarFive # ")]
    assert commands==["loady 0x40200000","echo course_size=$"+"{filesize}",f"crc32 0x40200000 {size:x}",
                      "load mmc 1:3 0x4a000000 "+ram_boot.DTB,"crc32 0x4a000000 e320",
                      "fdt addr 0x4a000000","fdt header","setenv fdt_high 0xffffffffffffffff",
                      "printenv fdt_high",ram_boot.BOOT],commands
    markers=[f"crc32 for 40200000 ... {end:x} ==> {crc}", "58144 bytes read",
             "crc32 for 4a000000 ... 4a00e31f ==> 4d9b2678","0xd00dfeed",
             "StarFive # "+ram_boot.BOOT,"Starting kernel ..."]
    pos=-1
    for token in markers:
        assert text.count(token)==1 and text.index(token)>pos,token
        pos=text.index(token)
    if n==9:
        result=board.serial_plus(text,crc,size)
    else:
        if n==5:
            assert text.count("LAB5_COPY_STRING_OK")==1
            assert "user exception" not in text
        else:
            assert text.count("user exception:")==text.count("user exception: load page fault")==1
            assert re.search(r"pid = 3, scause = 0x0*d, sepc = 0x[0-9a-f]+, stval = 0x0+\n",text)
            sequence=["LAB6_RUNNABLE_WHILE_SLEEP","LAB6_SLEEP_WAKE","LAB6_PASS","UART_SELFTEST_PASS"]
            assert all(text.count(k)==1 for k in sequence)
            assert all(text.index(a)<text.index(b) for a,b in zip(sequence,sequence[1:]))
        result=board.serial(text,case,crc)
    return dict(binary=filename,bytes=size,sha256=source_sha,crc32=crc,observation=result,log_sha256=sha(raw))

def check_repeats(logs):
    def commands(b):
        s=b.decode("utf8").replace("\r","")
        assert not any(marker in s for marker in ("_FAIL","panic","ERROR:","user exception"))
        chunks=s.split("oslab$ ")
        assert chunks[-1]==""
        return [tuple(item.split("\n",1)) for item in chunks[1:-1]]
    first,writes,stress=[commands(v) for v in logs]
    note="cat /fat/docs/note.txt|wc"
    readback="wc <report"
    sample=["demo",readback,"free"]
    assert [k for k,v in first]==["demo","cat abcd.txt|cat|cat|wc",note,"crc32 /fat/docs/chain.txt","/fat/ps.elf"]
    assert [k for k,v in writes]==[note,"free","cat /fat/docs/note.txt >report","echo complete >>report",
                                     "cat report",readback,"free"]+sample*2
    assert [k for k,v in stress]==[note,"free",readback]+sample*4+["schedtest stress","free"]
    expected={note:"2 8 44\n",readback:"3 9 53\n","cat /fat/docs/note.txt >report":"",
              "echo complete >>report":"","cat report":"read from FAT12\nwrite to the lab filesystem\ncomplete\n"}
    pages=[]
    rounds=0
    boosts=None
    for cmd,text in first+writes+stress:
        if cmd in expected:
            assert text==expected[cmd],cmd
        if cmd=="demo":
            assert text.endswith("DEMO_PASS checks=7 user_pages_restored=1\nexit 0\n")
            assert re.findall(r"^([A-Z]+)_PASS ",text,re.M)==["COW","MAP","MLFQ","PIPE","IO","KTHREAD","FAT","DEMO"]
            for token in ("fork pages=128 shared=128 extra_user_pages=2","store=1 read_pages=3 copies=4",
                          "wait balance kernel=0 user=0","pages_restored=128",
                          "map bytes=13000 reserved=4 resident=2 zero_tail=1",
                          "MAP_PASS private=1 split=1 close_unlink=1 same_inode=1",
                          "cpu q0=1 q1=2 q2=4 runs=4 demotions=2","wake level=1 promotions=1",
                          "PIPE_PASS records=192 bytes=14016 eof=1 close=1 restored=1",
                          "IO_PASS writers=2 records=48 bytes=49152 truncate=3 links=2",
                          "KTHREAD_PASS workers=4 rounds=8 offset=4 child=91 restored=1",
                          "FAT_PASS bytes=9001 map=3 readonly=1 dotdot=1"):
                assert text.count(token)==1,token
            rounds+=1
        if cmd=="free":
            row=re.fullmatch(r"free pages: kernel=(\d+) user=(\d+) bytes/page=4096 largest_kernel_block=(\d+)\n",text)
            assert row
            pages.append([int(i) for i in row.groups()])
        if cmd=="schedtest stress":
            m=re.fullmatch(r"cpu q0=1 q1=2 q2=4 runs=4 demotions=2\nwake level=1 promotions=1\n"
                           r"MLFQ_PASS workers=22 boosts=(\d+) restored=1\nexit 0\n",text)
            assert m and int(m[1])>0
            boosts=int(m[1])
    assert rounds==7 and len(pages)==10 and boosts
    assert len(set(r[1] for r in pages))==1
    assert pages[0]==pages[1] and all(row==pages[2] for row in pages[2:])
    assert pages[0][0]-pages[2][0]==1
    return dict(demos=rounds,readbacks=sum(k==readback for k,v in writes+stress),
                free_kernel_user_largest=pages,workers=22,boosts=boosts,
                log_sha256=[sha(log) for log in logs])

def repeat_inputs():
    return [(here/k).read_bytes() for k in ("plus.txt","ram-write.txt","ram-stress.txt")]

def rebuild():
    """Use the same branch exporter and compiler options as the course checks."""
    sys.path.insert(0,str(course))
    import verify as runner
    built={}
    with tempfile.TemporaryDirectory() as work:
        for case,(n,stem) in CASES.items():
            directory=Path(work)/f"lab-{n}"
            revision=runner.export(n,directory)
            opts=(["RAMDISK=1","TEST=shell","PLUS=1"] if n==9
                  else [f"TEST=lab{n}","SELFTEST=1"])
            built[case],_=board.build(directory,opts)
            print("BUILT",stem,revision)
    return built

def main():
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--rebuild",action="store_true",
                        help="compile from the course branches and check lengths, SHA-256 and CRC32")
    args=parser.parse_args()
    images=rebuild() if args.rebuild else None
    print("Checking firmware logs against", "fresh builds" if images else "recorded build hashes")
    declared=json.loads((here/"board.json").read_bytes())
    assert set(declared)==set(CASES)
    for name in CASES:
        info=declared[name]
        raw=(here/(name+".txt")).read_bytes()
        assert verify(name,raw,images)==info["result"], name
        assert re.fullmatch("[0-9a-f]{64}", info["private_raw_sha256"])
        assert info["included_offset"]+len(raw)==info["raw_bytes"]
        print("VF2 PASS", name, info["result"]["crc32"], info["result"]["observation"])
    summary=check_repeats(repeat_inputs())
    assert json.loads((here/"repeats.json").read_bytes())==summary
    print("RAM_RECHECK",summary["demos"],summary["readbacks"],summary["workers"],summary["boosts"])
    print("VF2_LOGS_VERIFIED")

if __name__=="__main__":
    if not __debug__:raise SystemExit("run without -O")
    main()
