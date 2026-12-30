"""Wrap RV64 PC-relative code in a PE32+ EFI application. No PE cross-linker needed."""
from pathlib import Path
from struct import pack_into
import sys

code = Path(sys.argv[1]).read_bytes()
raw = (len(code) + 511) & -512
reloc = 4096 + ((len(code) + 4095) & -4096)
image = bytearray(512 + raw + 512)
image[:2] = b'MZ'
pack_into('<I', image, 60, 64)
pack_into('<4sHHIIIHH', image, 64, b'PE\0\0', 0x5064, 2, 0, 0, 0, 240, 0x22)

# PE32+ optional header, 16 data directories. Subsystem 10 = EFI application.
opt = 88
pack_into('<H2xIIIIIQII', image, opt, 0x20b, raw, 512, 0, 4096, 4096, 0, 4096, 512)
pack_into('<II4xH', image, opt + 56, reloc + 4096, 512, 10)
pack_into('<I', image, opt + 108, 16)
pack_into('<II', image, opt + 112 + 5*8, reloc, 12)
section = '<8sIIII12xI'
pack_into(section, image, opt + 240, b'.text', len(code), 4096, raw, 512, 0x60000020)
pack_into(section, image, opt + 280, b'.reloc', 12, reloc, 512, 512 + raw, 0x42000040)
image[512:512 + len(code)] = code
# Two ABSOLUTE (padding) entries. All loader references are PC-relative.
pack_into('<IIHH', image, 512 + raw, 4096, 12, 0, 0)
Path(sys.argv[2]).write_bytes(image)
