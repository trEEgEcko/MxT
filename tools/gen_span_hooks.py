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
REGIONS = [('loop_t', [(0x46ef42, 0x46f1e0), (0x46f355, 0x46f515)], 0x46ef42, 0x46f1e0)]

def gen_region(name, ranges, entry, exit_):
    """Multi-range region with labels and gotos (loop with out-of-line handlers).  Flags: lres of the last flag writer feeds je/jne (test/dec only);
    CF is tracked as a variable (rcl/rcr use it); at the exit the lazy flags are those of the loop's dec."""
    ins = []; raws = []
    for (A, B) in ranges:
        raw, i1 = disasm(A, B); raws.append(raw); ins += i1
    addrs = {a for a, t in ins}
    targets = set()
    for a, t in ins:
        m = re.match(r'(je|jne|jmp)\s+0x([0-9a-f]+)$', t)
        if m:
            tg = int(m.group(2), 16)
            if tg not in addrs: raise SystemExit(f'{name}: jump {a:x} leaves the region ({tg:x})')
            targets.add(tg)
    last_main = ranges[0][1]
    leaders = set(targets) | {ins[0][0]} | {A for A, B in ranges}
    for k, (a, t) in enumerate(ins[:-1]):
        if re.match(r'(je|jne|jmp)\s', t): leaders.add(ins[k + 1][0])
    # instruction counts per basic block
    cnt = {}; cur = None
    for a, t in ins:
        if a in leaders: cur = a; cnt[cur] = 0
        cnt[cur] += 1
    body = []
    for k, (a, t) in enumerate(ins):
        op, _, rest = t.partition(' '); rest = rest.strip()
        ops = [x.strip() for x in re.split(r',(?![^\[]*\])', rest)] if rest else []
        cm = f'/* {a:x}: {" ".join(t.split())} */'
        if a in targets: body.append(f'L_{a:x}:;')
        if a in leaders: body.append(f'    n += {cnt[a]};')
        nxt = ins[k + 1][0] if k + 1 < len(ins) else None
        ends_main = (a + 0 < last_main and (nxt is None or nxt >= last_main or nxt != a + 0)) and False
        if op.startswith('f'):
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
        if op == 'dec': body.append(f'{cm} {{ uint32_t x_ = {ops[0]}; {ops[0]} = x_ - 1; la = x_; lb = 1; lres = {ops[0]}; lcf = cf; lop = L_DEC; }}'); continue
        if op in ('je', 'jne', 'jmp'):
            tg = int(ops[0], 16)
            if op != 'jmp':
                j = k - 1
                while ins[j][1].split()[0] in ('mov', 'nop') and ins[j][0] not in leaders: j -= 1      # movs do not touch flags
                prev = ins[j][1].split()[0]
                assert prev in ('test', 'dec'), f'{a:x}: {op} must follow test/dec, follows {prev}'
            cond = {'je': 'if (lres == 0u) ', 'jne': 'if (lres != 0u) ', 'jmp': ''}[op]
            body.append(f'{cm} {cond}goto L_{tg:x};')
            if a == last_main - 6 or (nxt is not None and nxt == ranges[1][0] and op != 'jmp'): body.append('    goto done;')
            continue
        if op == 'test':
            d, s2 = ops[0], ops[1]
            x = r8get(d) if d in R8 else d; y = r8get(s2) if s2 in R8 else val(s2)
            body.append(f'{cm} {{ lres = {x} & {y}; cf = 0; }}'); continue
        if op in ('rcl', 'rcr'):
            assert ops[0] == 'edi' and ops[1] == '1'
            body.append(f'{cm} {{ uint32_t o_ = edi; ' + ('edi = (o_ << 1) | cf; cf = o_ >> 31;' if op == 'rcl' else 'edi = (o_ >> 1) | (cf << 31); cf = o_ & 1u;') + ' }'); continue
        d, s2 = ops[0], ops[1]
        if op == 'mov':
            if d in R8 and s2 in R8: body.append(f'{cm} {r8set(d, r8get(s2))}')
            elif d in R8 and 'PTR' in s2: body.append(f'{cm} {r8set(d, f"rd({mem(s2)}, 1)")}')
            elif d in R32 and s2 in R32: body.append(f'{cm} {d} = {s2};')
            elif d in R32 and ('PTR' in s2 or s2.startswith('ds:')): body.append(f'{cm} {d} = rd({mem(s2)}, 4);')
            elif d.startswith('BYTE PTR') and s2 in R8: body.append(f'{cm} wr({mem(d)}, 1, {r8get(s2)});')
            elif 'PTR' in d and s2 in R32: body.append(f'{cm} wr({mem(d)}, 4, {s2});')
            else: raise SystemExit('unsupported mov: ' + t)
        elif op in ('shl', 'shr', 'sar'):
            n = int(s2, 16)
            if op == 'sar': body.append(f'{cm} cf = ((int32_t){d} >> {n - 1}) & 1u; {d} = (uint32_t)((int32_t){d} >> {n});')
            else:
                cfx = f'cf = ({d} >> {32 - n}) & 1u;' if op == 'shl' else f'cf = ({d} >> {n - 1}) & 1u;'
                body.append(f'{cm} {cfx} {d} = {d} {"<<" if op=="shl" else ">>"} {n};')
        elif op == 'sub': body.append(f'{cm} {{ uint32_t x_ = {d}, y_ = {val(s2)}; {d} = x_ - y_; cf = x_ < y_; }}')
        elif op in ('or', 'and'):
            sym = '|' if op == 'or' else '&'
            body.append(f'{cm} {{ uint32_t x_ = {d}, y_ = {val(s2)}; {d} = x_ {sym} y_; cf = 0; }}')
        elif op in ('add', 'adc'):
            carry = 'cf' if op == 'adc' else '0u'
            body.append(f'{cm} {{ uint32_t x_ = {d}, y_ = {val(s2)}, c_ = {carry}; uint64_t t_ = (uint64_t)x_ + y_ + c_; {d} = (uint32_t)t_; cf = (uint32_t)(t_ >> 32); }}')
        else: raise SystemExit('unhandled ' + t)
    P = f'PH_{name.upper()}'
    import zlib as z
    crc = 0
    for raw in raws: crc = z.crc32(raw, crc)
    o = [f'#define {P}_FIRST 0x{entry:x}u\n#define {P}_END 0x{exit_:x}u\n#define {P}_CRC 0x{crc:08x}u',
         f'static void ph_{name}(x86_cpu *c, const dins *d) {{   /* region 0x{ranges[0][0]:x}..0x{ranges[0][1]:x} + 0x{ranges[1][0]:x}..0x{ranges[1][1]:x} */',
         '    (void)d; uint32_t *R = c->r; uint64_t n = 0;',
         '    uint32_t eax = R[EAX], ebx = R[EBX], ecx = R[ECX], edx = R[EDX], esi = R[ESI], edi = R[EDI], ebp = R[EBP], esp = R[ESP], cf = f_cf(c);',
         '    uint32_t la = 0, lb = 0, lcf = 0, lres = 0, lop = 0; (void)la; (void)lb; (void)lcf; (void)lop;']
    o += ['    ' + b if not b.startswith('L_') else b for b in body]
    o.append('done:\n    R[EAX]=eax; R[EBX]=ebx; R[ECX]=ecx; R[EDX]=edx; R[ESI]=esi; R[EDI]=edi; R[EBP]=ebp; R[ESP]=esp;')
    o.append('    c->la = la; c->lb = lb; c->lres = lres; c->lcf = lcf; c->lop = lop;')
    o.append(f'    c->icount += n - 1;\n    c->eip = {P}_END;\n}}')
    return '\n'.join(o), crc, ranges

print('/* GENERATED by tools/gen_span_hooks.py from MANXTT.EXE - do not edit by hand. */')
for n, A, B, lp in SEGS: print(gen(n, A, B, lp))
regs = []
for n, rg, en, ex in REGIONS:
    txt, crc, rr = gen_region(n, rg, en, ex); print(txt); regs.append((n, rr))
print('static const struct { uint32_t first, end, crc; hfn fn; uint32_t first2, end2; } span_hooks[] = {')
for n, A, B, lp in SEGS: print(f'    {{ PH_{n.upper()}_FIRST, PH_{n.upper()}_END, PH_{n.upper()}_CRC, ph_{n}, 0, 0 }},')
for n, rr in regs: print(f'    {{ {rr[0][0]:#x}u, {rr[0][1]:#x}u, PH_{n.upper()}_CRC, ph_{n}, {rr[1][0]:#x}u, {rr[1][1]:#x}u }},')
print('};')
