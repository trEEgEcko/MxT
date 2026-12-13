#!/usr/bin/env python3
"""mkpe.py - build tiny synthetic PE32 test programs for the host (no game needed).
usage: mkpe.py MODE out.exe     MODE = churn | leak | null | frag
  churn : 200x { VirtualAlloc 4 MB, check it is zeroed, touch it, VirtualFree } then ExitProcess(0)   (2=not zeroed, 3=alloc failed)
  leak  : VirtualAlloc 4 MB forever, never free, NO null check -> runs out of heap, then writes through NULL (crash)
  null  : read [0] immediately (crash)
  frag  : allocate 100 x 1 MB, free them all, then allocate ONE 110 MB block (needs coalescing); ExitProcess(3) if that fails"""
import struct, sys
mode, out = sys.argv[1], sys.argv[2]
BASE, TEXT_RVA, IDATA_RVA = 0x400000, 0x10000, 0x20000
IAT = BASE + IDATA_RVA + 0x50                      # [VirtualAlloc, VirtualFree, ExitProcess, 0]
VA, VF, EP = IAT, IAT + 4, IAT + 8
def call(addr): return b'\xff\x15' + struct.pack('<I', addr)
def push8(v): return b'\x6a' + bytes([v])
def push32(v): return b'\x68' + struct.pack('<I', v)
code = b''
if mode == 'spin':
    code = b'\x0f\xc8\x41\xeb\xfb'      # L: bswap eax (slow path) ; inc ecx ; jmp L  - endless, for the profiler test
elif mode == 'null':
    code = b'\xa1\x00\x00\x00\x00' + push8(0) + call(EP)
elif mode == 'frag':
    code += b'\xbe' + struct.pack('<I', 100) + b'\xbf' + struct.pack('<I', 0x440000)       # mov esi,100 ; mov edi,table
    l1 = len(code)
    code += push8(4) + push32(0x1000) + push32(0x100000) + push8(0) + call(VA)
    code += b'\x85\xc0' + b'\x0f\x84' + b'\0\0\0\0'; f1 = len(code) - 4              # test eax,eax ; jz fail
    code += b'\x89\x07' + b'\x83\xc7\x04' + b'\x4e' + b'\x0f\x85' + struct.pack('<i', l1 - (len(code) + 3 + 1 + 6 + 2))
    code += b'\xbe' + struct.pack('<I', 100) + b'\xbf' + struct.pack('<I', 0x440000)
    l2 = len(code)
    code += push32(0x8000) + push8(0) + b'\xff\x37' + call(VF)                             # VirtualFree([edi], 0, MEM_RELEASE)
    code += b'\x83\xc7\x04' + b'\x4e' + b'\x0f\x85' + struct.pack('<i', l2 - (len(code) + 3 + 1 + 6))
    code += push8(4) + push32(0x1000) + push32(110 << 20) + push8(0) + call(VA)             # the big one
    code += b'\x85\xc0' + b'\x0f\x84' + b'\0\0\0\0'; f2 = len(code) - 4
    code += b'\xc6\x80' + struct.pack('<I', (110 << 20) - 1) + b'\x01'                    # touch the last byte
    code += push8(0) + call(EP)
    fail = len(code); code += push8(3) + call(EP)
    for f in (f1, f2): code = code[:f] + struct.pack('<i', fail - (f + 4)) + code[f + 4:]
else:
    code += b'\xbe' + struct.pack('<I', 200)                      # mov esi, 200
    loop = len(code)
    code += push8(4) + push32(0x1000) + push32(0x400000) + push8(0) + call(VA)   # eax = VirtualAlloc(0, 4MB, COMMIT, RW)
    fail_patch = None
    if mode == 'churn':
        code += b'\x85\xc0' + b'\x0f\x84' + b'\0\0\0\0'; fail_patch = len(code) - 4   # test eax,eax ; jz fail
        code += b'\x80\xb8' + struct.pack('<I', 0x3fffff) + b'\x00'                  # cmp byte [eax+0x3fffff], 0
        code += b'\x0f\x85' + b'\0\0\0\0'; bad_patch = len(code) - 4                  # jne bad
    code += b'\xc6\x00\x5a'                                                          # mov byte [eax], 0x5a      (NULL here = crash in 'leak')
    code += b'\xc6\x80' + struct.pack('<I', 0x3fffff) + b'\x5a'                      # mov byte [eax+0x3fffff], 0x5a
    if mode == 'churn':
        code += push32(0x8000) + push8(0) + b'\x50' + call(VF)                       # VirtualFree(eax, 0, MEM_RELEASE)
    code += b'\x4e'                                                                  # dec esi
    code += b'\x0f\x85' + struct.pack('<i', loop - (len(code) + 6))                  # jnz loop
    code += push8(0) + call(EP)
    if mode == 'churn':
        fail = len(code); code += push8(3) + call(EP)
        bad = len(code);  code += push8(2) + call(EP)
        code = code[:fail_patch] + struct.pack('<i', fail - (fail_patch + 4)) + code[fail_patch + 4:]
        code = code[:bad_patch] + struct.pack('<i', bad - (bad_patch + 4)) + code[bad_patch + 4:]
assert len(code) < 0x200
idata = bytearray(0x200)
struct.pack_into('<5I', idata, 0, IDATA_RVA + 0x40, 0, 0, IDATA_RVA + 0x30, IDATA_RVA + 0x50)   # descriptor (terminator = zeros after it)
idata[0x30:0x30 + 13] = b'KERNEL32.dll\0'
for i, nm in enumerate([b'VirtualAlloc', b'VirtualFree', b'ExitProcess']):
    off = 0x60 + 0x10 * i
    idata[off + 2:off + 2 + len(nm) + 1] = nm + b'\0'
    struct.pack_into('<I', idata, 0x40 + 4 * i, IDATA_RVA + off)
    struct.pack_into('<I', idata, 0x50 + 4 * i, IDATA_RVA + off)
hdr = bytearray(0x400)
hdr[0:2] = b'MZ'; struct.pack_into('<I', hdr, 0x3c, 0x40)
hdr[0x40:0x44] = b'PE\0\0'
struct.pack_into('<HHIIIHH', hdr, 0x44, 0x14c, 2, 0, 0, 0, 224, 0x103)          # COFF: machine, nsec, ..., optsz, chars
o = 0x58
struct.pack_into('<H', hdr, o, 0x10b)
struct.pack_into('<I', hdr, o + 16, TEXT_RVA)                                     # entry
struct.pack_into('<I', hdr, o + 28, BASE)
struct.pack_into('<II', hdr, o + 32, 0x1000, 0x200)                               # section / file alignment
struct.pack_into('<I', hdr, o + 56, 0x90000)                                      # size of image
struct.pack_into('<I', hdr, o + 92, 16)                                           # number of data dirs
struct.pack_into('<II', hdr, o + 104, IDATA_RVA, 0x100)                           # import directory
sh = o + 224
def section(i, name, rva, raw_off, raw_sz, chars):
    struct.pack_into('<8sIIIIIIHHI', hdr, sh + 40 * i, name, 0x1000, rva, raw_sz, raw_off, 0, 0, 0, 0, chars)
section(0, b'.text', TEXT_RVA, 0x400, 0x200, 0x60000020)
section(1, b'.idata', IDATA_RVA, 0x600, 0x200, 0xC0000040)
open(out, 'wb').write(bytes(hdr) + code.ljust(0x200, b'\xcc') + bytes(idata))
