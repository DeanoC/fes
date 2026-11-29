#!/usr/bin/env python3
"""build_sttiming_st.py BOOT.bin OUT.st: wrap the assembled sttiming boot code in a
single-sided 80x1x9 Atari ST floppy image (368,640 bytes) with an executable boot
sector (word checksum 0x1234) and empty FAT12 file system."""
import struct
import sys

code = open(sys.argv[1], 'rb').read()
if len(code) > 0x1FE - 0x1E:
    raise SystemExit(f'boot code is {len(code)} bytes; at most {0x1FE - 0x1E}')
SECTORS, SPF, DIRS = 720, 5, 112
boot = bytearray(512)
boot[0:2] = b'\x60\x1c'                      # bra.s $1e
boot[2:8] = b'FESTIM'
boot[8:11] = b'\x15\x28\x00'                 # serial
struct.pack_into('<HBHBHHBHHHH', boot, 0x0B, 512, 2, 1, 2, DIRS, SECTORS, 0xF8, SPF, 9, 1, 0)
boot[0x1E:0x1E + len(code)] = code
total = sum(struct.unpack('>255H', boot[:510])) & 0xFFFF
struct.pack_into('>H', boot, 510, (0x1234 - total) & 0xFFFF)
assert sum(struct.unpack('>256H', boot)) & 0xFFFF == 0x1234
image = bytearray(SECTORS * 512)
image[:512] = boot
for fat in range(2):
    off = 512 * (1 + fat * SPF)
    image[off:off + 3] = b'\xf8\xff\xff'
open(sys.argv[2], 'wb').write(image)
