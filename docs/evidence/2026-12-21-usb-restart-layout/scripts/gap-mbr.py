"""Rig test image: end the firmware partition one 4096-byte block early and
put an MBR in that block whose entry 0 is the FAT32 data volume (start 1,
size = the data entry's size). Refuses an image that is not laid out as
expected or whose gap block holds data (all 0x00 or all 0xFF padding is accepted)."""
import sys, struct
f = open(sys.argv[1], 'r+b'); b = bytearray(f.read(512))
t0, (s0, n0) = b[450], struct.unpack_from('<II', b, 454)
t1, (s1, n1) = b[466], struct.unpack_from('<II', b, 470)
assert t0 == 0 and t1 == 0x0b and s0 + n0 == s1, (t0, s0, n0, t1, s1, n1)
struct.pack_into('<I', b, 458, n0 - 1)
f.seek(0); f.write(b)
gap = s1 - 1
f.seek(gap * 4096); old = f.read(4096)
assert old.count(0) == 4096 or old.count(0xff) == 4096, 'gap block holds data'
m = bytearray(4096); e = bytearray(16)
e[1:4] = b'\xfe\xff\xff'; e[4] = 0x0b; e[5:8] = b'\xfe\xff\xff'
struct.pack_into('<II', e, 8, 1, n1)
m[446:462] = e; m[510:512] = b'\x55\xaa'
f.seek(gap * 4096); f.write(m); f.close()
print('gap block', gap, 'nested MBR: entry 0 start 1 size', n1)
