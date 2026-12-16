#!/usr/bin/env python3
"""Generates src/x86_persp.inc: native versions of the straight-line 16-pixel blocks of the game's texture mappers, by transliterating the
code of MANXTT.EXE (objdump, intel syntax) into C.   usage: tools/gen_span_hooks.py MANXTT.EXE > src/x86_persp.inc   (needs objdump)
Exactness rules: every instruction is reproduced in order, including the carry flag chain (CF is taken from the incoming flags, updated by
add/adc/shl/shr/or/and) and the lazy flags the interpreter would hold after the block; x87 instructions are executed IN PLACE by the
reference interpreter (registers are spilled around those that address memory through a register); instruction count is exact."""
import re, subprocess, sys, tempfile, zlib
exe = open(sys.argv[1], 'rb').read()
SEGS = [('a', 0x46e5b5, 0x46e6c3, False), ('b', 0x46cddc, 0x46ceaf, False), ('c', 0x46cec0, 0x46cf93, False), ('loop_a', 0x46e514, 0x46e6e6, True)]
R32 = {'eax','ebx','ecx','edx','esi','edi','ebp','esp'}
R8 = {'al':('eax',0),'ah':('eax',8),'bl':('ebx',0),'bh':('ebx',8),'cl':('ecx',0),'dl':('edx',0),'dh':('edx',8),'ch':('ecx',8)}
def val(x):
    if x in R32: return x
    if re.fullmatch(r'0x[0-9a-f]+', x): return x + 'u'
    raise SystemExit('bad operand ' + x)
def r8get(r): reg, sh = R8[r]; return f'(({reg} >> {sh}) & 0xffu)'
def r8set(r, v): reg, sh = R8[r]; return f'{reg} = ({reg} & ~(0xffu << {sh})) | (({v}) & 0xffu) << {sh};'
def mem(s):
    m = re.match(r'(?:DWORD|BYTE) PTR (.*)', s) or re.match(r'()(ds:.*)', s); e = m.group(m.lastindex)
    if e.startswith('ds:'): return e[3:] + 'u'
    m = re.fullmatch(r'\[(e[a-z]{2})(?:([+-])(0x[0-9a-f]+))?\]', e)
    if not m: raise SystemExit('bad mem ' + e)
    return f'({m.group(1)}' + (f' {m.group(2)} {m.group(3)}u' if m.group(2) else '') + ')'
def disasm(A, B):
    raw = exe[A - 0x410000 + 0x400:B - 0x410000 + 0x400]
    with tempfile.NamedTemporaryFile(suffix='.bin') as f:
        f.write(raw); f.flush()
        out = subprocess.run(['objdump', '-D', '-b', 'binary', '-mi386', '-M', 'intel', f'--adjust-vma={A:#x}', f.name], capture_output=True, text=True).stdout
    ins = []
    for ln in out.splitlines():
        m = re.match(r'\s*([0-9a-f]+):\t(?:[0-9a-f]{2} )+\s*\t(.*)$', ln)
        if m: ins.append((int(m.group(1), 16), m.group(2).strip()))
    assert ins and ins[0][0] == A, 'disassembly start mismatch'
    return raw, ins
FLAGW = ('add', 'adc', 'or', 'and', 'shl', 'shr', 'sar', 'sub', 'dec')
def gen(name, A, B, loop=False):
    raw, ins = disasm(A, B)
    lastw = max((i for i, (a, t) in enumerate(ins) if t.split()[0] in FLAGW), default=None)
    if not loop and lastw is not None and ins[lastw][1].split()[0] in ('shl', 'shr', 'sar', 'sub', 'dec'): raise SystemExit(f'{name}: last flag writer unsupported')
    body = []; nfpu = 0
    for i, (a, t) in enumerate(ins):
        op, _, rest = t.partition(' '); rest = rest.strip()
        ops = [x.strip() for x in re.split(r',(?![^\[]*\])', rest)] if rest else []
        cm = f'/* {a:x}: {" ".join(t.split())} */'
        if op.startswith('f'):
            nfpu += 1
            AR = {'fadd': 0, 'fmul': 1, 'fdiv': 6}
            if op in AR and 'PTR' in rest: body.append(f'{cm} *ST(c, 0) = farith({AR[op]}, *ST(c, 0), fload_f32({mem(ops[0])}));')
            elif op in AR and ops[0] == 'st' and ops[1].startswith('st('): body.append(f'{cm} *ST(c, 0) = farith({AR[op]}, *ST(c, 0), *ST(c, {int(ops[1][3:-1])}));')
            elif op == 'fxch': i_ = int(ops[0][3:-1]); body.append(f'{cm} {{ double t_ = *ST(c, 0); *ST(c, 0) = *ST(c, {i_}); *ST(c, {i_}) = t_; }}')
            elif op == 'fld' and ops[0].startswith('st('): body.append(f'{cm} fpush(c, *ST(c, {int(ops[0][3:-1])}));')
            elif op == 'fld' and 'PTR' in rest: body.append(f'{cm} fpush(c, fload_f32({mem(ops[0])}));')
            elif op == 'fistp' and ops[0].startswith('DWORD'): body.append(f'{cm} fstore_int(c, {mem(ops[0])}, 4, *ST(c, 0), 0); fpop(c);')
            else: raise SystemExit('unsupported x87: ' + t)
            continue
        if op == 'nop': body.append(cm); continue
        if op == 'push': body.append(f'{cm} esp -= 4; wr(esp, 4, {val(ops[0])});'); continue
        if op == 'pop': body.append(f'{cm} {ops[0]} = rd(esp, 4); esp += 4;'); continue
        if op == 'dec':
            body.append(f'{cm} {{ uint32_t x_ = {ops[0]}; {ops[0]} = x_ - 1; la = x_; lb = 1; lres = {ops[0]}; lcf = cf; lop = L_DEC; }}'); continue
        if op == 'jne':
            assert loop and i == len(ins) - 1 and int(ops[0], 16) == A and ins[i - 2][1].startswith('dec'), 'jne only as the back edge after dec'
            body.append(f'{cm} if (lres != 0) continue; break;'); continue
        d, s = ops[0], ops[1]
        fl = ''
        if op == 'mov':
            if d in R8 and s in R8: body.append(f'{cm} {r8set(d, r8get(s))}')
            elif d in R8 and 'PTR' in s: body.append(f'{cm} {r8set(d, f"rd({mem(s)}, 1)")}')
            elif d in R32 and s in R32: body.append(f'{cm} {d} = {s};')
            elif d in R32 and ('PTR' in s or s.startswith('ds:')): body.append(f'{cm} {d} = rd({mem(s)}, 4);')
            elif 'PTR' in d and s in R32: body.append(f'{cm} wr({mem(d)}, 4, {s});')
            else: raise SystemExit('unsupported mov: ' + t)
        elif op in ('shl', 'shr', 'sar'):
            n = int(s, 16)
            if op == 'sar': body.append(f'{cm} cf = ((int32_t){d} >> {n - 1}) & 1u; {d} = (uint32_t)((int32_t){d} >> {n});')
            else:
                cfx = f'cf = ({d} >> {32 - n}) & 1u;' if op == 'shl' else f'cf = ({d} >> {n - 1}) & 1u;'
                body.append(f'{cm} {cfx} {d} = {d} {"<<" if op=="shl" else ">>"} {n};')
        elif op == 'sub':
            body.append(f'{cm} {{ uint32_t x_ = {d}, y_ = {val(s)}; {d} = x_ - y_; cf = x_ < y_; }}')
        elif op in ('or', 'and'):
            sym = '|' if op == 'or' else '&'
            fl = ' la = x_; lb = y_; lres = ' + d + '; lop = L_LOGIC;' if i == lastw else ''
            body.append(f'{cm} {{ uint32_t x_ = {d}, y_ = {val(s)}; {d} = x_ {sym} y_; cf = 0;{fl} }}')
        elif op in ('add', 'adc'):
            carry = 'cf' if op == 'adc' else '0u'
            fl = f' la = x_; lb = y_; lcf = c_; lres = {d}; lop = {"L_ADC" if op=="adc" else "L_ADD"};' if i == lastw else ''
            body.append(f'{cm} {{ uint32_t x_ = {d}, y_ = {val(s)}, c_ = {carry}; uint64_t t_ = (uint64_t)x_ + y_ + c_; {d} = (uint32_t)t_; cf = (uint32_t)(t_ >> 32);{fl} }}')
        else: raise SystemExit('unhandled ' + t)
    n = len(ins)
    P = f'PH_{name.upper()}'
    o = [f'#define {P}_FIRST 0x{A:x}u\n#define {P}_END 0x{B:x}u\n#define {P}_NINS {n}\n#define {P}_NFPU {nfpu}\n#define {P}_CRC 0x{zlib.crc32(raw):08x}u',
         f'static void ph_{name}(x86_cpu *c, const dins *d) {{   /* 0x{A:x}..0x{B:x}: {n} instructions, {nfpu} x87 */',
         '    (void)d; uint32_t *R = c->r;',
         '    uint32_t eax = R[EAX], ebx = R[EBX], ecx = R[ECX], edx = R[EDX], esi = R[ESI], edi = R[EDI], ebp = R[EBP], esp = R[ESP], cf = f_cf(c);',
         '    uint32_t la = 0, lb = 0, lcf = 0, lres = 0, lop = 0; (void)la; (void)lb; (void)lcf; (void)lres; (void)lop; (void)cf;']
    if loop: o.append('    uint32_t iters = 0;\n    for (;;) { iters++;')
    o += ['    ' + b for b in body]
    if loop: o.append('    }')
    o.append('    R[EAX]=eax; R[EBX]=ebx; R[ECX]=ecx; R[EDX]=edx; R[ESI]=esi; R[EDI]=edi; R[EBP]=ebp; R[ESP]=esp;')
    if lastw is not None: o.append('    c->la = la; c->lb = lb; c->lres = lres; c->lcf = lcf; c->lop = lop;')
    if loop: o.append(f'    c->icount += (uint64_t)iters * {P}_NINS - 1;')
    else: o.append(f'    c->icount += {P}_NINS - 1;')
    o.append(f'    c->eip = {P}_END;\n}}')
    return '\n'.join(o)
print('/* GENERATED by tools/gen_span_hooks.py from MANXTT.EXE - do not edit by hand. */')
for n, A, B, lp in SEGS: print(gen(n, A, B, lp))
print('static const struct { uint32_t first, end, crc; hfn fn; } span_hooks[] = {')
for n, A, B, lp in SEGS: print(f'    {{ PH_{n.upper()}_FIRST, PH_{n.upper()}_END, PH_{n.upper()}_CRC, ph_{n} }},')
print('};')
