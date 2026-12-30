#!/usr/bin/env python3
"""VisionFive 2 v1.3B, direct USB serial on Linux. RAM-only boot."""
import argparse, json, re, subprocess as sp, sys, time
from pathlib import Path
from verify_board import course, CASES, ram_boot as rb, board

class PacedPort:
    def __init__(self,port):
        self.port=port
    def __getattr__(self,key):
        return getattr(self.port,key)
    def write(self,data):
        for i in range(0,len(data),8):
            count=self.port.write(data[i:i+8])
            rb.require(count==len(data[i:i+8]),"short command write")
            if i+8<len(data):
                time.sleep(.012)
        return len(data)

class Console(rb.Session):
    def upload(self,path,meta):
        self.port.write(b"loady 0x40200000\r")
        ready=self.expect(b"115200 bps...", exact=True)
        rb.require("(ymodem)" in ready.lower() and "0x40200000" in ready, "unexpected loady target")
        print("Sending",path.name,meta["file_size"],"bytes to RAM",flush=True)
        rb.send_ymodem(self.port,path)
        receipt=self.expect(rb.PROMPT,timeout=10)
        size=re.search(r"Total Size\s*=\s*0x([a-fA-F0-9]+)\s*=\s*(\d+) Bytes",receipt)
        rb.require(size and int(size[1],16)==int(size[2])==meta["file_size"],"check loady length")
        value=self.line("echo course_size=$"+"{filesize}")
        rb.require(re.findall(r"^course_size=([0-9a-fA-F]+)$",value,re.M)==[meta["length_hex"]],"size mismatch")
        self.crc(0x40200000,meta["file_size"],meta["crc32"])
        dtb=self.line("load mmc 1:3 0x4a000000 "+rb.DTB)
        rb.require(re.search(r"^58144 bytes read\b",dtb,re.M),"DTB size")
        self.crc(0x4a000000,58144,"4d9b2678")
        rb.require("error" not in self.line("fdt addr 0x4a000000").lower(),"DTB address")
        rb.require("d00dfeed" in self.line("fdt header").lower(),"DTB header")
        self.line("setenv fdt_high 0xffffffffffffffff")
        rb.require("fdt_high=0xffffffffffffffff" in self.line("printenv fdt_high"),"fdt_high")
        self.port.write(rb.BOOT.encode()+b"\r")

def preflight(s,resume):
    if resume:
        s.port.write(b"\r")
    else:
        print("Waiting for the cold boot. Connect the board power now.",flush=True)
        header=s.expect(b"Hit any key to stop autoboot",600)
        rb.require("U-Boot 2021.10" in header and "StarFive VisionFive V2" in header,
                   "unexpected board or firmware")
        s.port.write(b" ")
    s.expect(rb.PROMPT)
    rb.require("U-Boot 2021.10" in s.line("version"),"unexpected firmware")
    rb.check_layout(s.line("bdinfo"))
    rb.require("ymodem" in s.line("help loady").lower(),"no YMODEM")
    rb.require("booti -" in s.line("help booti"),"no booti")
    # After a cold start, reading the partition table initializes SD card 1.
    rb.require("sdio1@16020000: 1" in s.line("mmc list"),"wrong SD controller")
    parts=s.line("part list mmc 1")
    rb.require(re.search(r'^\s*3\s+0x00004000\s+0x00035fff\s+"EFI System"',parts,re.M),
               "unexpected partition layout")
    rb.require("sdio1@16020000: 1 (SD)" in s.line("mmc list"),"not original SD slot")
    # The firmware may use the bare DTB name before distro boot sets a subfolder.
    name=Path(rb.DTB).name
    labels=re.findall(r"^fdtfile=(.*)$",s.line("printenv fdtfile"),re.M)
    rb.require(labels in ([name],["starfive/"+name]),"unexpected board revision")
    files=s.line("ls mmc 1:3 "+rb.DTB.rsplit("/",1)[0]+"/")
    rb.require(re.search(r"^\s*58144\s+"+re.escape(name)+r"\s*$",files,re.M),"DTB or length mismatch")
    print("Preflight OK. SD1 GPT p3, 4 GiB, U-Boot, VF2 v1.3B, DTB 58144 bytes.",flush=True)

def main():
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument("case",choices=["probe",*CASES])
    parser.add_argument("--results",type=Path,default=course/"results",help="root of the verify.py output")
    parser.add_argument("--port",required=True)
    parser.add_argument("--out",type=Path,required=True)
    parser.add_argument("--resume",action="store_true",help="only when stopped at the U-Boot prompt")
    a=parser.parse_args()
    if not __debug__ or not re.fullmatch(r"/dev/tty(USB|ACM)\d+",a.port):
        parser.error("use a USB serial device and run without -O")
    import serial
    if a.case!="probe":
        n,stem=CASES[a.case]
        image=a.results/f"lab-{n}"/"vf2"/(stem+".bin")
        meta=rb.check_image(image)
    rb.require(sp.run(["fuser","-s",a.port]).returncode==1,"port busy")
    with a.out.open("xb") as log, serial.Serial(a.port,115200,timeout=.1,write_timeout=3,exclusive=True) as port:
        s=Console(PacedPort(port),log)
        preflight(s,a.resume)
        if a.case=="probe":
            return
        s.upload(image,meta)
        lab=stem.split("-")[0]
        s.observe(lab)
    text=a.out.read_bytes().decode(errors="replace")
    result=(board.serial_plus(text,meta["crc32"],meta["file_size"]) if n==9 else board.serial(text,lab,meta["crc32"]))
    print("VF2_VERIFIED",lab,json.dumps(result))

if __name__=="__main__":
    main()
