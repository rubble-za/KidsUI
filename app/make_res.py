"""Packs the icon and manifest into a Win32 .res file for the compiler: make_res.py app.ico app.manifest out.res"""
import struct, sys
ico, man, out = open(sys.argv[1],'rb').read(), open(sys.argv[2],'rb').read(), open(sys.argv[3],'wb')
def res(typ, name, data):
    head = struct.pack('<HHHH', 0xFFFF, typ, 0xFFFF, name) + struct.pack('<IHHII', 0, 0x1030, 0, 0, 0)
    out.write(struct.pack('<II', len(data), len(head) + 8) + head + data + b'\0' * (-len(data) % 4))
res(0, 0, b'')
n = struct.unpack('<HHH', ico[:6])[2]; group = struct.pack('<HHH', 0, 1, n)
for i in range(n):
    e = ico[6 + 16*i : 22 + 16*i]; size, off = struct.unpack('<II', e[8:]); res(3, i + 1, ico[off:off+size]); group += e[:12] + struct.pack('<H', i + 1)
res(14, 1, group); res(24, 1, man)
