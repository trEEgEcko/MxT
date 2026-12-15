#!/usr/bin/env python3
"""mkpe_trace.py OUT.exe - synthetic PE that calls the traced game addresses (stubs placed at the real VAs) to test the tracer.
Sequence: Glyph before any text line (must NOT log), LineAdd (arms), Glyph, ListOrigin, SpriteAt."""
import struct, sys
BASE = 0x400000
def call(frm, to): return b'\xe8' + struct.pack('<i', to - (frm + 5))
def mov(r, v): return bytes([0xb8 + r]) + struct.pack('<I', v)      # eax0 ecx1 edx2 ebx3 esp4 ebp5 esi6 edi7
IAT = BASE + 0x20050; a = 0x410000; m = b''
def add(b):
    global m; m += b
def C(to): add(call(a + len(m), to))
def st(addr, val): add(b'\xc7\x05' + struct.pack('<II', addr, val))
for off, val in ((0x1c, 16), (0x1e, 16), (0x20, 100), (0x24, 50), (0x28, 16 << 16), (0x2c, 16 << 16)): st(0x440000 + off, val)   # glyph descriptor
st(0x440300 + 0x38, 0); st(0x440300 + 0x48, 192); st(0x440300 + 0x20, 0); st(0x440300 + 0x28, 640)                              # display list object
st(0x440500 + 0x18, 0x0040); st(0x440500 + 0x1a, 0x0050); st(0x440500 + 0x1c, 25); st(0x440500 + 0x1e, 30)                      # sprite instance (x=64,y=80)
st(0x440800 - 0x1c, 192); st(0x440800 - 0x2c, 0)                                                                                # [ebp-0x1c]=xoff
add(mov(0, 0x440000)); C(0x46b4b0)
add(mov(0, 0x440100)); add(mov(2, 0x410100)); add(mov(3, 1)); C(0x456cd0)
add(mov(0, 0x440000)); C(0x46b4b0)
add(mov(7, 0x440300)); add(mov(0, 192)); add(mov(5, 0x440800)); C(0x457e37)
add(mov(6, 0x440500)); C(0x4580d6)
st(0x440900 + 0x8c, 0x410180)                                                         # vtable[0x8c] -> stub 'ret 4'
add(mov(6, 0x440900)); add(mov(3, 200)); add(mov(1, 144)); add(mov(2, 0x440500)); add(b'\x6a\x00'); add(b'\xff\x96\x8c\x00\x00\x00')   # call *0x8c(%esi) at x=200,y=144
add(b'\x6a\x00\xff\x15' + struct.pack('<I', IAT + 8))
code = (m.ljust(0x100, b'\xcc') + b'ARE YOU SURE\0').ljust(0x180, b'\xcc') + b'\xc2\x04\x00'
code = code.ljust(0x300, b'\xcc')
idata = bytearray(0x200); IR = 0x20000
struct.pack_into('<5I', idata, 0, IR + 0x40, 0, 0, IR + 0x30, IR + 0x50); idata[0x30:0x30 + 13] = b'KERNEL32.dll\0'
for i, nm in enumerate([b'VirtualAlloc', b'VirtualFree', b'ExitProcess']):
    off = 0x60 + 0x10 * i; idata[off + 2:off + 2 + len(nm) + 1] = nm + b'\0'
    struct.pack_into('<I', idata, 0x40 + 4 * i, IR + off); struct.pack_into('<I', idata, 0x50 + 4 * i, IR + off)
stubs = [(0x56cd0, b'\xc3'), (0x6b4b0, b'\xc3'), (0x57e37, b'\x89\x45\xe4\xc3'), (0x580d6, b'\xc3')]
hdr = bytearray(0x400); hdr[0:2] = b'MZ'; struct.pack_into('<I', hdr, 0x3c, 0x40); hdr[0x40:0x44] = b'PE\0\0'
struct.pack_into('<HHIIIHH', hdr, 0x44, 0x14c, 2 + len(stubs), 0, 0, 0, 224, 0x103)
o = 0x58; struct.pack_into('<H', hdr, o, 0x10b); struct.pack_into('<I', hdr, o + 16, 0x10000); struct.pack_into('<I', hdr, o + 28, BASE)
struct.pack_into('<II', hdr, o + 32, 0x10, 0x10); struct.pack_into('<I', hdr, o + 56, 0x90000); struct.pack_into('<I', hdr, o + 92, 16); struct.pack_into('<II', hdr, o + 104, IR, 0x100)
sh = o + 224; raw = 0x400; body = b''
def sec(i, name, rva, data, ch):
    global raw, body
    struct.pack_into('<8sIIIIIIHHI', hdr, sh + 40 * i, name, len(data), rva, len(data), raw, 0, 0, 0, 0, ch); body += data; raw += len(data)
sec(0, b'.text', 0x10000, code, 0x60000020); sec(1, b'.idata', 0x20000, bytes(idata), 0xC0000040)
for i, (r, b) in enumerate(stubs): sec(2 + i, b'.s%d' % i, r, b, 0x60000020)
open(sys.argv[1], 'wb').write(bytes(hdr) + body)
