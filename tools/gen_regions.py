#!/usr/bin/env python3
"""Region compiler.  Transliterates whole hot regions (loops with branches, several entries and exits) of MANXTT.EXE into C, using the interpreter's own
helpers for everything that is not trivially exact.  usage: tools/gen_regions.py MANXTT.EXE > src/x86_regions.inc   (needs objdump)

Design (all of it is checked at run time by the verify mode, see x86_fill.inc):
 * Registers live in C locals; entering a region loads them from the cpu, every exit stores them back.
 * Flags use the interpreter's lazy scheme (la, lb, lres, lcf, lop) kept in locals; a conditional jump stores them to the cpu and calls cond_l().
   Flag writers whose flags are dead (overwritten before any reader on every path, exits analysed in the exe) are emitted without any flag work.
 * Shifts whose flags are live go through the interpreter's shiftop(); x87 goes through the interpreter's own helpers (ST/fpush/fpop/farith/...).
 * call/ret/jumps leaving the region are exits (the call itself is NOT executed natively); instruction counts are exact per basic block.
"""
import re, subprocess, sys, tempfile, zlib

exe = bytearray(open(sys.argv[1], 'rb').read())
OFF0 = lambda v: v - 0x410000 + 0x400
# the host patches the loaded image in memory (1024x480 wide build, layout centring, see src/host.c).  Region code is generated from the PATCHED
# bytes so that the run-time CRC check (which looks at the patched memory) matches; a patch group switched off by a mxt_*_off file simply makes the
# affected region fail the CRC check (region not installed = safe).
import os
PATCHES = []
_hp = os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', 'src', 'host.c')
for m in re.finditer(r'\{(0x[0-9a-fA-F]{6}), (\d), \{([^}]*)\}, \{([^}]*)\}\}', open(_hp).read()):
    va, n = int(m.group(1), 16), int(m.group(2))
    old = [int(x, 16) for x in m.group(3).split(',')][:n]; neu = [int(x, 16) for x in m.group(4).split(',')][:n]
    if list(exe[OFF0(va):OFF0(va) + n]) == old:
        exe[OFF0(va):OFF0(va) + n] = bytes(neu); PATCHES.append((va, n, neu))
exe = bytes(exe)
OFF = lambda v: v - 0x410000 + 0x400

R32 = ['eax', 'ecx', 'edx', 'ebx', 'esp', 'ebp', 'esi', 'edi']
R16 = {'ax': 'eax', 'cx': 'ecx', 'dx': 'edx', 'bx': 'ebx', 'sp': 'esp', 'bp': 'ebp', 'si': 'esi', 'di': 'edi'}
R8 = {'al': ('eax', 0), 'cl': ('ecx', 0), 'dl': ('edx', 0), 'bl': ('ebx', 0), 'ah': ('eax', 8), 'ch': ('ecx', 8), 'dh': ('edx', 8), 'bh': ('ebx', 8)}


class Ins:
    def __init__(s, a, raw, t):
        s.a, s.raw, s.t = a, raw, t
        s.op, _, rest = t.partition(' ')
        rest = rest.strip()
        s.ops = [x.strip() for x in re.split(r',(?![^\[]*\])', rest)] if rest else []


def _objdump(A, B):
    raw = exe[OFF(A):OFF(B)]
    with tempfile.NamedTemporaryFile(suffix='.bin') as f:
        f.write(raw); f.flush()
        out = subprocess.run(['objdump', '-D', '-b', 'binary', '-mi386', '-M', 'intel', f'--adjust-vma={A:#x}', f.name], capture_output=True, text=True).stdout
    L = []
    for ln in out.splitlines():
        m = re.match(r'\s*([0-9a-f]+):\t((?:[0-9a-f]{2} )+)\s*\t(.*)$', ln)
        if m:
            L.append(Ins(int(m.group(1), 16), [int(x, 16) for x in m.group(2).split()], ' '.join(m.group(3).split())))
            continue
        m = re.match(r'\s*([0-9a-f]+):\t((?:[0-9a-f]{2} ?)+)\s*$', ln)             # continuation line of a long instruction
        if m and L: L[-1].raw += [int(x, 16) for x in m.group(2).split()]
    return L


def disasm_bytes(A, B):
    """linear disassembly that re-synchronises after code padding: after a ret / unconditional jmp followed by zero bytes, the next instruction
    is the first non-zero byte (compilers pad functions with zeros, which would otherwise shift the decoding of the next function)"""
    raw = exe[OFF(A):OFF(B)]
    L = []; pos = A
    while pos < B:
        part = _objdump(pos, B)
        cut = None
        for k, i in enumerate(part):
            if (i.op in ('ret', 'jmp')) and k + 1 < len(part):
                nx = i.a + len(i.raw)
                if exe[OFF(nx)] == 0 and (i.op == 'ret' or not i.ops[0].startswith('0x') is False):
                    cut = k; break
        if cut is None: L += part; break
        L += part[:cut + 1]
        nx = part[cut].a + len(part[cut].raw)
        while nx < B and exe[OFF(nx)] == 0: nx += 1
        pos = nx
    return raw, L


# ---------------------------------------------------------------- operands
def imm(x): return int(x, 16) & 0xffffffff


def is_imm(x): return re.fullmatch(r'-?0x[0-9a-f]+', x) is not None


def memexpr(s):
    """'DWORD PTR [edx+esi*4+0x4c]' / 'BYTE PTR ds:0x4935b4' -> (size, C address expression)"""
    m = re.match(r'(BYTE|WORD|DWORD|QWORD) PTR (.*)', s)
    sz = {'BYTE': 1, 'WORD': 2, 'DWORD': 4, 'QWORD': 8}[m.group(1)] if m else 0
    e = m.group(2) if m else s
    if e.startswith('ds:'): return sz, f'{imm(e[3:])}u'
    m = re.fullmatch(r'\[(.*)\]', e)
    if not m: raise SystemExit('bad memory operand ' + s)
    terms = re.findall(r'([+-]?)\s*(e[a-z]{2}(?:\*\d)?|0x[0-9a-f]+)', m.group(1).replace('+', ' +').replace('-', ' -'))
    parts = []
    for sign, t in terms:
        sg = '-' if sign == '-' else '+'
        if t.startswith('e'):
            if '*' in t: r, k = t.split('*'); parts.append((sg, f'({r} * {k}u)'))
            else: parts.append((sg, t))
        else: parts.append((sg, f'{int(t, 16)}u'))
    expr = '0u'
    for sg, t in parts: expr += f' {sg} {t}'
    return sz, f'({expr})'


def kind(o):
    if o in R32: return 'r32'
    if o in R16: return 'r16'
    if o in R8: return 'r8'
    if is_imm(o): return 'imm'
    if 'PTR' in o or o.startswith('ds:') or o.startswith('['): return 'mem'
    raise SystemExit('operand? ' + o)


def rv(o, sz=4):
    k = kind(o)
    if k == 'r32': return o
    if k == 'r16': return f'({R16[o]} & 0xffffu)'
    if k == 'r8': r, sh = R8[o]; return f'(({r} >> {sh}) & 0xffu)'
    if k == 'imm': return f'{imm(o)}u'
    s2, e = memexpr(o); return f'rd({e}, {s2 or sz})'


def wv(o, v, sz=4):
    k = kind(o)
    if k == 'r32': return f'{o} = {v};'
    if k == 'r16': r = R16[o]; return f'{r} = ({r} & 0xffff0000u) | (({v}) & 0xffffu);'
    if k == 'r8': r, sh = R8[o]; return f'{r} = ({r} & ~(0xffu << {sh})) | ((({v}) & 0xffu) << {sh});'
    s2, e = memexpr(o); return f'wr({e}, {s2 or sz}, {v});'


def opsize(ins):
    for o in ins.ops:
        k = kind(o)
        if k == 'r32': return 4
        if k == 'r16': return 2
        if k == 'r8': return 1
        if k == 'mem':
            s2, _ = memexpr(o)
            if s2: return s2
    return 4


# ---------------------------------------------------------------- flag classification
JCC = {'je': 4, 'jne': 5, 'jb': 2, 'jae': 3, 'jbe': 6, 'ja': 7, 'js': 8, 'jns': 9, 'jl': 12, 'jge': 13, 'jle': 14, 'jg': 15}
READS = ('adc', 'sbb', 'rcl', 'rcr', 'inc', 'dec', 'pushfd', 'lahf', 'cmc') + tuple(JCC)
FULLW = ('add', 'adc', 'sub', 'sbb', 'cmp', 'and', 'or', 'xor', 'test', 'shl', 'shr', 'sar', 'neg')
FLAGW = FULLW + ('inc', 'dec', 'rcl', 'rcr')


def reads_flags(i): return i.op in READS or i.op.startswith('set') or i.op.startswith('cmov')


def exit_flags_live(addr, depth=0):
    """Are flags live at `addr` (code outside the region)?  Scan the straight line; unknown -> live."""
    if depth > 3: return True
    raw, L = disasm_bytes(addr, addr + 96)
    for i in L[:24]:
        if reads_flags(i): return True
        if i.op in FULLW: return False
        if i.op == 'jmp' and re.match(r'0x[0-9a-f]+$', i.ops[0]): return exit_flags_live(int(i.ops[0], 16), depth + 1)
        if i.op == 'call' and re.match(r'0x[0-9a-f]+$', i.ops[0]): return exit_flags_live(int(i.ops[0], 16), depth + 1)
        if i.op in ('ret', 'leave') or i.op.startswith('j') or i.op in ('loop', 'int', 'iret', 'hlt', '(bad)'): return True
    return True


# ---------------------------------------------------------------- x87 (mirrors fpu() in x86.c)
FMAP = [0, 1, 0, 0, 5, 4, 7, 6]


def x87(i):
    opc, mrm = i.raw[0], i.raw[1]
    sub, mod, rm = (mrm >> 3) & 7, mrm >> 6, mrm & 7
    mem = mod != 3
    addr = memexpr(i.ops[-1])[1] if mem else None
    if opc in (0xd8, 0xdc, 0xda, 0xde):
        if mem:
            b = {0xd8: f'fload_f32({addr})', 0xdc: f'fload_f64({addr})', 0xda: f'fload_int({addr}, 4)', 0xde: f'fload_int({addr}, 2)'}[opc]
            if sub in (2, 3): return f'fcmp(c, *ST(c, 0), {b});' + (' fpop(c);' if sub == 3 else '')
            return f'*ST(c, 0) = farith({sub}, *ST(c, 0), {b});'
        if opc == 0xd8:
            if sub in (2, 3): return f'fcmp(c, *ST(c, 0), *ST(c, {rm}));' + (' fpop(c);' if sub == 3 else '')
            return f'*ST(c, 0) = farith({sub}, *ST(c, 0), *ST(c, {rm}));'
        if opc in (0xdc, 0xde):
            if opc == 0xde and sub == 3 and rm == 1: return 'fcmp(c, *ST(c, 0), *ST(c, 1)); fpop(c); fpop(c);'
            if sub in (2, 3): raise SystemExit('fcom unsupported: ' + i.t)
            s = f'*ST(c, {rm}) = farith({FMAP[sub]}, *ST(c, {rm}), *ST(c, 0));'
            return s + (' fpop(c);' if opc == 0xde else '')
        raise SystemExit('x87 da reg unsupported: ' + i.t)
    if opc == 0xd9:
        if mem:
            if sub == 0: return f'fpush(c, fload_f32({addr}));'
            if sub in (2, 3): return f'{{ float f_ = (float)*ST(c, 0); uint32_t fb_; memcpy(&fb_, &f_, 4); wr({addr}, 4, fb_); }}' + (' fpop(c);' if sub == 3 else '')
            if sub == 5: return f'c->fcw = (uint16_t)rd({addr}, 2);'
            if sub == 7: return f'wr({addr}, 2, c->fcw);'
            raise SystemExit('x87 d9 mem unsupported: ' + i.t)
        if sub == 0: return f'fpush(c, *ST(c, {rm}));'
        if sub == 1: return f'{{ double t_ = *ST(c, 0); *ST(c, 0) = *ST(c, {rm}); *ST(c, {rm}) = t_; }}'
        if sub == 5 and rm == 0: return 'fpush(c, 1.0);'
        if sub == 5 and rm == 6: return 'fpush(c, 0.0);'
        if sub == 4 and rm == 0: return '*ST(c, 0) = -*ST(c, 0);'
        if sub == 4 and rm == 1: return '*ST(c, 0) = fabs(*ST(c, 0));'
        if sub == 7 and rm == 4: return '*ST(c, 0) = frnd(c, *ST(c, 0));'
        raise SystemExit('x87 d9 reg unsupported: ' + i.t)
    if opc == 0xdb and mem:
        if sub == 0: return f'fpush(c, fload_int({addr}, 4));'
        if sub in (2, 3): return f'fstore_int(c, {addr}, 4, *ST(c, 0), 0);' + (' fpop(c);' if sub == 3 else '')
        raise SystemExit('x87 db unsupported: ' + i.t)
    if opc == 0xdd and mem:
        if sub == 0: return f'fpush(c, fload_f64({addr}));'
        if sub in (2, 3): return f'{{ double d_ = *ST(c, 0); uint32_t db_[2]; memcpy(db_, &d_, 8); wr({addr}, 4, db_[0]); wr({addr} + 4, 4, db_[1]); }}' + (' fpop(c);' if sub == 3 else '')
        raise SystemExit('x87 dd mem unsupported: ' + i.t)
    if opc == 0xdd and not mem:
        if sub == 0: return '(void)0; /* ffree */'
        if sub == 2: return f'*ST(c, {rm}) = *ST(c, 0);'
        if sub == 3: return f'*ST(c, {rm}) = *ST(c, 0); fpop(c);'
        raise SystemExit('x87 dd reg unsupported: ' + i.t)
    if opc == 0xdf and mem:
        if sub == 0: return f'fpush(c, fload_int({addr}, 2));'
        if sub in (2, 3): return f'fstore_int(c, {addr}, 2, *ST(c, 0), 0);' + (' fpop(c);' if sub == 3 else '')
        if sub == 5: return f'fpush(c, fload_int({addr}, 8));'
        if sub == 7: return f'fstore_int(c, {addr}, 8, *ST(c, 0), 0); fpop(c);'
    if opc == 0xdf and not mem and sub == 4 and rm == 0: return 'eax = (eax & 0xffff0000u) | sw_top(c);'
    raise SystemExit('x87 unsupported: ' + i.t)


# ---------------------------------------------------------------- the compiler
def auto_entries(func, region):
    """entry points of `region` seen from the rest of `func`: the region start, the address after every call inside it, jump targets from outside it"""
    F0, F1 = func; R0, R1 = region
    raw, L = disasm_bytes(F0, F1)
    ent = {R0}
    for i in L:
        inreg = R0 <= i.a < R1
        if i.op == 'call' and inreg: ent.add(i.a + len(i.raw))
        m = re.match(r'(j\w+)\s+0x([0-9a-f]+)$', i.t)
        if m and not inreg:
            t = int(m.group(2), 16)
            if R0 <= t < R1: ent.add(t)
    return sorted(e for e in ent if exe[OFF(e)] != 0)     # a call that never returns leaves padding behind it: not an entry


def gen_region(name, ranges, entries):
    ins = []
    raws = []
    for (A, B) in ranges:
        raw, L = disasm_bytes(A, B); raws.append(raw); ins += L
    idx = {i.a: k for k, i in enumerate(ins)}
    inside = lambda a: a in idx
    for e in entries: assert e in idx, f'entry {e:x} is not an instruction of the region'
    # --- successors, leaders, exits
    exits = {}            # label -> (target eip)  (exit reasons)
    succ = []
    leaders = set(entries) | {ins[0].a} | {A for A, B in ranges}
    for k, i in enumerate(ins):
        nxt = ins[k + 1].a if k + 1 < len(ins) else None
        # fallthrough that does not continue inside the same range
        end_of_range = any(i is not None and (k + 1 == len(ins) or ins[k + 1].a != (i.a + len(i.raw))) for _ in [0])
        i.fall = i.a + len(i.raw)
        if i.op == 'jmp':
            t = int(i.ops[0], 16); succ.append([t]); leaders.add(t)
            if nxt is not None: leaders.add(nxt)
        elif i.op in JCC:
            t = int(i.ops[0], 16); succ.append([t, i.fall]); leaders.add(t); leaders.add(i.fall)
        elif i.op in ('call', 'ret'):
            succ.append([]); leaders.add(i.a)
            if nxt is not None: leaders.add(nxt)
        else:
            succ.append([i.fall])
    # --- liveness of the flags (1 bit)
    EXL = {}
    def exit_live(t):
        if t not in EXL: EXL[t] = exit_flags_live(t)
        return EXL[t]
    n = len(ins)
    live_in = [False] * n
    live_out = [False] * n
    changed = True
    while changed:
        changed = False
        for k in range(n - 1, -1, -1):
            i = ins[k]
            if i.op in ('call', 'ret'): lo = exit_live(i.a) if i.op == 'call' else True
            else:
                lo = False
                for t in succ[k]:
                    lo = lo or (live_in[idx[t]] if inside(t) else exit_live(t))
            li = reads_flags(i) or (lo and i.op not in FULLW)
            if lo != live_out[k] or li != live_in[k]: live_out[k] = lo; live_in[k] = li; changed = True
    # --- basic-block instruction counts
    cnt = {}; cur = None
    for i in ins:
        if i.a in leaders: cur = i.a; cnt[cur] = 0
        if i.op not in ('call', 'ret'): cnt[cur] += 1
    P = f'RG_{name.upper()}'
    body = []
    exit_ids = []

    def EXIT(t, live): return f'{{ c->eip = 0x{t:x}u; fl = {1 if live else 0}; goto done; }}'

    flush = 'c->la = la; c->lb = lb; c->lres = lres; c->lcf = lcf; c->lop = lop;'
    reload = 'la = c->la; lb = c->lb; lres = c->lres; lcf = c->lcf; lop = c->lop; cf = f_cf(c);'
    stepped = set()
    bid = {a_: k_ for k_, a_ in enumerate(sorted(leaders & set(idx)))}
    STEPCODE = lambda a, fall: f'c->eip = 0x{a:x}u; R[EAX] = eax; R[EBX] = ebx; R[ECX] = ecx; R[EDX] = edx; R[ESI] = esi; R[EDI] = edi; R[EBP] = ebp; R[ESP] = esp; {flush} for (int g_ = 0; c->eip != 0x{fall:x}u && g_ < 4 && !c->stopped; g_++) x86_step(c); if (c->stopped) {{ c->icount += n - 1; return 1; }} eax = R[EAX]; ebx = R[EBX]; ecx = R[ECX]; edx = R[EDX]; esi = R[ESI]; edi = R[EDI]; ebp = R[EBP]; esp = R[ESP]; {reload}'
    def gen_one(k, i):
        a = i.a; op = i.op; ops = i.ops; need = live_out[k]
        cm = f'/* {a:x}: {i.t} */'
        out = []
        if a in leaders:
            out.append(f'L_{a:x}:; RGCOV(0x{a:x}u); RGB(rg_{name}_seen, {bid[a]}); n += @@{a:x}@@;')
        if op == 'nop': out.append(cm); return out
        if op == 'call' or op == 'ret' or (op == 'jmp' and not re.fullmatch(r'0x[0-9a-f]+', ops[0])):
            out.append(f'{cm} ' + EXIT(a, exit_live(a) if op == 'call' else True)); return out
        if op == 'jmp':
            t = int(ops[0], 16)
            out.append(f'{cm} ' + (f'goto L_{t:x};' if inside(t) else EXIT(t, exit_live(t)))); return out
        if op in JCC:
            t = int(ops[0], 16)
            tgt = f'goto L_{t:x};' if inside(t) else EXIT(t, exit_live(t))
            out.append(f'{cm} {flush} if (cond_l(c, {JCC[op]})) {tgt}')
            f = i.fall
            if not inside(f): out.append('    ' + EXIT(f, exit_live(f)))
            return out
        if op.startswith('j') or op in ('loop', 'loope', 'loopne', 'jecxz', 'jcxz'):
            raise RuntimeError('control flow not supported: ' + i.t)
        if op == 'fwait': out.append(cm); return out
        if op == 'fstcw': out.append(f'{cm} wr({memexpr(ops[0])[1]}, 2, c->fcw);'); return out          # 9b d9 /7: two interpreter instructions (weight 2)
        if op == 'fstsw' and ops[0] == 'ax': out.append(f'{cm} eax = (eax & 0xffff0000u) | sw_top(c);'); return out
        if op.startswith('f'):
            out.append(f'{cm} {x87(i)}'); return out
        if op.startswith('set') and ('j' + op[3:]) in JCC:
            out.append(f'{cm} {{ {flush} uint32_t v_ = (uint32_t)cond_l(c, {JCC["j" + op[3:]]}); {wv(ops[0], "v_", 1)} }}'); return out
        if op == 'push':
            out.append(f'{cm} {{ uint32_t v_ = {rv(ops[0])}; esp -= 4; wr(esp, 4, v_); }}'); return out
        if op == 'pop':
            out.append(f'{cm} {{ uint32_t v_ = rd(esp, 4); esp += 4; {wv(ops[0], "v_")} }}'); return out
        if op == 'leave':
            out.append(f'{cm} esp = ebp; ebp = rd(esp, 4); esp += 4;'); return out
        if op == 'enter':
            assert ops[1] == '0x0'
            out.append(f'{cm} esp -= 4; wr(esp, 4, ebp); ebp = esp; esp -= {imm(ops[0])}u;'); return out
        if op == 'cdq': out.append(f'{cm} edx = (uint32_t)((int32_t)eax >> 31);'); return out
        if op == 'cwde': out.append(f'{cm} eax = (uint32_t)(int32_t)(int16_t)eax;'); return out
        if op == 'lea':
            out.append(f'{cm} {wv(ops[0], memexpr(ops[1])[1])}'); return out
        if op == 'mov':
            sz = opsize(i)
            out.append(f'{cm} {wv(ops[0], rv(ops[1], sz), sz)}'); return out
        if op in ('movzx', 'movsx'):
            assert kind(ops[0]) == 'r32'
            ssz = 1 if (kind(ops[1]) == 'r8' or (kind(ops[1]) == 'mem' and memexpr(ops[1])[0] == 1)) else 2
            v = rv(ops[1], ssz)
            if op == 'movsx': v = f'(uint32_t)(int32_t)(int{ssz*8}_t){v}'
            out.append(f'{cm} {wv(ops[0], v)}'); return out
        if op == 'not':
            d = ops[0]; sz = opsize(i); out.append(f'{cm} {{ uint32_t r_ = ~{rv(d, sz)}; {wv(d, "r_", sz)} }}'); return out
        if op == 'sahf':
            out.append(f'{cm} {{ {flush} fl_flush(c); c->eflags = (c->eflags & ~0xd5u) | ((eax >> 8) & 0xd5u) | 2u; {reload} }}'); return out
        if op in ('imul', 'mul'):
            assert not need, 'imul/mul with live flags'
            if len(ops) == 3:
                assert kind(ops[0]) == 'r32'
                out.append(f'{cm} {wv(ops[0], f"(uint32_t)((int32_t){rv(ops[1])} * (int32_t){rv(ops[2])})")}'); return out
            if len(ops) == 2:
                assert kind(ops[0]) == 'r32'
                out.append(f'{cm} {wv(ops[0], f"(uint32_t)((int32_t){rv(ops[0])} * (int32_t){rv(ops[1])})")}'); return out
            assert opsize(i) == 4
            if op == 'mul': out.append(f'{cm} {{ uint64_t p_ = (uint64_t)eax * {rv(ops[0])}; eax = (uint32_t)p_; edx = (uint32_t)(p_ >> 32); }}'); return out
            out.append(f'{cm} {{ int64_t p_ = (int64_t)(int32_t)eax * (int32_t){rv(ops[0])}; eax = (uint32_t)p_; edx = (uint32_t)((uint64_t)p_ >> 32); }}'); return out
        if op in ('shl', 'shr', 'sar'):
            d = ops[0]; assert kind(d) == 'r32'; nbits = int(ops[1], 16) & 31 if ops[1] != '1' else 1
            sym = {'shl': '<<', 'shr': '>>', 'sar': '>>'}[op]
            if need:
                code = {'shl': 4, 'shr': 5, 'sar': 7}[op]
                out.append(f'{cm} {{ {flush} fl_flush(c); {d} = shiftop(c, {code}, {d}, {nbits}, 4); {reload} }}')
            elif op == 'sar': out.append(f'{cm} {d} = (uint32_t)((int32_t){d} >> {nbits});')
            else: out.append(f'{cm} {d} = {d} {sym} {nbits};')
            return out
        if op in ('rcl', 'rcr'):
            d = ops[0]; assert kind(d) == 'r32'
            rcount = 1 if ops[1] == '1' else imm(ops[1])
            out.append(f'{cm} {{ {flush} fl_flush(c); {d} = shiftop(c, {2 if op == "rcl" else 3}, {d}, {rcount}, 4); {reload} }}'); return out
        if op in ('inc', 'dec'):
            d = ops[0]; sz = opsize(i); assert sz == 4
            delta = '+ 1u' if op == 'inc' else '- 1u'
            lopn = 'L_INC' if op == 'inc' else 'L_DEC'
            fl = f' la = x_; lb = 1; lres = r_; lcf = cf; lop = {lopn};' if need else ''
            out.append(f'{cm} {{ uint32_t x_ = {rv(d)}, r_ = x_ {delta}; {wv(d, "r_")}{fl} }}'); return out
        if op == 'neg':
            d = ops[0]; assert opsize(i) == 4
            fl = ' la = 0; lb = x_; lres = r_; lop = L_SUB; cf = (x_ != 0);' if need else ''
            out.append(f'{cm} {{ uint32_t x_ = {rv(d)}, r_ = 0u - x_; {wv(d, "r_")}{fl} }}'); return out
        if op in ('add', 'adc', 'sub', 'cmp', 'and', 'or', 'xor', 'test') and len(ops) == 2:
            d, s2 = ops[0], ops[1]; sz = opsize(i)
            if sz != 4:
                ALUC = {'add': 0, 'or': 1, 'adc': 2, 'and': 4, 'sub': 5, 'xor': 6, 'cmp': 7, 'test': 4}
                X, Y = rv(d, sz), rv(s2, sz)
                sym = {'add': '+', 'sub': '-', 'and': '&', 'test': '&', 'or': '|', 'xor': '^'}
                if need:
                    w = '' if op in ('cmp', 'test') else wv(d, 'r_', sz)
                    out.append(f'{cm} {{ uint32_t x_ = {X}, y_ = {Y}, r_; {flush} fl_flush(c); r_ = alu(c, {ALUC[op]}, x_, y_, {sz}); {w} {reload} }}')
                elif op in ('cmp', 'test'): out.append(cm)
                else:
                    assert op != 'adc', 'dead-flag byte adc not supported'
                    out.append(f'{cm} {{ uint32_t x_ = {X}, y_ = {Y}, r_ = x_ {sym[op]} y_; {wv(d, "r_", sz)} }}')
                return out
            X, Y = rv(d), rv(s2)
            if op in ('add', 'adc'):
                cin = 'cf' if op == 'adc' else '0u'
                fl = f' cf = (uint32_t)(t_ >> 32); la = x_; lb = y_; lcf = c_; lres = r_; lop = {"L_ADC" if op == "adc" else "L_ADD"};' if need else ''
                out.append(f'{cm} {{ uint32_t x_ = {X}, y_ = {Y}, c_ = {cin}; uint64_t t_ = (uint64_t)x_ + y_ + c_; uint32_t r_ = (uint32_t)t_; {wv(d, "r_")}{fl} }}')
            elif op in ('sub', 'cmp'):
                fl = ' cf = x_ < y_; la = x_; lb = y_; lres = r_; lop = L_SUB;' if need else ''
                w = wv(d, 'r_') if op == 'sub' else ''
                if op == 'cmp' and not need: out.append(cm)
                else: out.append(f'{cm} {{ uint32_t x_ = {X}, y_ = {Y}, r_ = x_ - y_; {w}{fl} }}')
            else:
                sym = {'and': '&', 'or': '|', 'xor': '^', 'test': '&'}[op]
                fl = ' cf = 0; la = x_; lb = y_; lres = r_; lop = L_LOGIC;' if need else ''
                w = wv(d, 'r_') if op != 'test' else ''
                if op == 'test' and not need: out.append(cm)
                else: out.append(f'{cm} {{ uint32_t x_ = {X}, y_ = {Y}, r_ = x_ {sym} y_; {w}{fl} }}')
            return out
        raise RuntimeError(f'unsupported instruction {a:x}: {i.t}')
    for k, i in enumerate(ins):
        try: code = gen_one(k, i)
        except (RuntimeError, SystemExit, AssertionError, ValueError, KeyError, TypeError, IndexError, AttributeError) as ex:
            if isinstance(ex, RuntimeError) and str(ex).startswith('control flow'): raise
            stepped.add(i.a)
            code = []
            if i.a in leaders: code.append(f'L_{i.a:x}:; RGCOV(0x{i.a:x}u); RGB(rg_{name}_seen, {bid[i.a]}); n += @@{i.a:x}@@;')
            code.append(f'/* {i.a:x}: {i.t} */ {{ {STEPCODE(i.a, i.fall)} }}')
            if i.op in ('cmpxchg',): raise
        body.extend(code)
    for a_, v_ in cnt.items(): pass
    cnt2 = {}; cur = None
    for i in ins:
        if i.a in leaders: cur = i.a; cnt2[cur] = 0
        if i.op not in ('call', 'ret') and i.a not in stepped and not (i.op == 'jmp' and not re.fullmatch(r'0x[0-9a-f]+', i.ops[0])): cnt2[cur] += 2 if i.op in ('fstcw', 'fstsw') else 1
    body = [re.sub(r'@@([0-9a-f]+)@@', lambda m: str(cnt2[int(m.group(1), 16)]), b_) for b_ in body]
    # fall off the end of the last range
    last = ins[-1]
    if last.op not in ('jmp', 'call', 'ret'):
        body.append('    ' + EXIT(last.fall, exit_live(last.fall)))
    crc = 0
    for raw in raws: crc = zlib.crc32(raw, crc)
    o = [f'#define {P}_CRC 0x{crc:08x}u',
         f'static uint8_t rg_{name}_seen[{len(bid)}];',
         f'static const uint32_t rg_{name}_entries[] = {{ ' + ', '.join(f'0x{e:x}u' for e in entries) + ' };',
         f'static const uint32_t rg_{name}_stops[] = {{ ' + (', '.join(f'0x{i.a:x}u' for i in ins if i.op in ('call', 'ret')) or '0') + ' };',
         f'static int rg_{name}_run(x86_cpu *c, uint32_t entry) {{    /* returns 1 if the flags are live at the exit, 0 if dead, -1 bad entry */',
         '    uint32_t *R = c->r; uint64_t n = 0; int fl = 1, nv = 0;',
         '    uint32_t eax = R[EAX], ebx = R[EBX], ecx = R[ECX], edx = R[EDX], esi = R[ESI], edi = R[EDI], ebp = R[EBP], esp = R[ESP];',
         '    uint32_t la = c->la, lb = c->lb, lcf = c->lcf, lres = c->lres, lop = c->lop, cf = f_cf(c);',
         '    (void)la; (void)lb; (void)lcf; (void)lres; (void)lop; (void)cf;',
         '    switch (entry) {'] + [f'    case 0x{e:x}u: goto L_{e:x};' for e in entries] + ['    default: return -1;', '    }']
    o += ['    ' + b if not b.startswith('L_') else b for b in body]
    o.append('done:\n    R[EAX] = eax; R[EBX] = ebx; R[ECX] = ecx; R[EDX] = edx; R[ESI] = esi; R[EDI] = edi; R[EBP] = ebp; R[ESP] = esp;')
    o.append(f'    c->la = la; c->lb = lb; c->lres = lres; c->lcf = lcf; c->lop = lop;\n    c->icount += n - 1;\n    return fl + (nv ? 2 : 0);\n}}')
    return '\n'.join(o), crc, ins


FUNCS = {   # name: (function range, region)
    'scan_o2': ((0x46c8ac, 0x46d03b), (0x46ca7b, 0x46d012)),     # opaque second mapper
    'scan_t2': ((0x46d200, 0x46df47), (0x46d3cf, 0x46df1e)),     # transparent second mapper
    'scan_op': ((0x46df48, 0x46e857), (0x46e059, 0x46e84f)),     # opaque perspective mapper
    'scan_tp': ((0x46e96c, 0x46f355), (0x46ea7f, 0x46f34d)),     # transparent perspective mapper
    'edge_a':  ((0x46d03b, 0x46d127), (0x46d03b, 0x46d127)),     # edge helper of the 2nd mapper (whole function)
    'edge_b':  ((0x46d127, 0x46d1fd), (0x46d127, 0x46d1fd)),
    'vtx_xf':  ((0x45cdc0, 0x45cef0), (0x45cdc0, 0x45cef0)),     # vertex transform + clip codes
    'span_af': ((0x473b76, 0x473e48), (0x473b76, 0x473e48)),     # affine span function (v38 16-pixel hook is inside)
    'edge_c':  ((0x46e857, 0x46e96c), (0x46e857, 0x46e96c)),     # perspective mapper edge helpers
    'edge_d':  ((0x46f355, 0x46f600), (0x46f355, 0x46f600)),
    'vtx_a':   ((0x45cd10, 0x45cdc0), (0x45cd10, 0x45cdc0)),
    'vtx_b':   ((0x45cef0, 0x45cfd0), (0x45cef0, 0x45cfd0)),
    'cull':    ((0x45ca70, 0x45cc20), (0x45ca70, 0x45cc20)),
    'dlist':   ((0x44b440, 0x44baa4), (0x44b440, 0x44baa4)),     # display-list interpreter
    'objloop': ((0x457aa4, 0x4587d0), (0x457aa4, 0x4587d0)),     # object table walker with the x87 setup code
    'sprobj':  ((0x4748e0, 0x475e5c), (0x4748e0, 0x475e5c)),
}
HEAVY = ('scan_o2', 'scan_t2', 'scan_op', 'scan_tp', 'span_af')     # the pixel loops: verified by sampling (first 300 calls + every 128th), the rest by novelty (every basic block is verified on its first executions)
REGIONS = [(n, [reg], auto_entries(fn, reg)) for n, (fn, reg) in FUNCS.items()]

print('/* GENERATED by tools/gen_regions.py from MANXTT.EXE - do not edit by hand. */')
tab = []
for name, ranges, entries in REGIONS:
    txt, crc, ins = gen_region(name, ranges, entries)
    print(txt)
    tab.append((name, ranges, entries, crc))
print('/* patch sites inside regions (the host applies them to the loaded image; tests call x86_test_patches() to do the same) */')
inreg = [(va, n, neu) for (va, n, neu) in PATCHES if any(r0 <= va < r1 for _, rs, _, _ in tab for (r0, r1) in rs)]
print('void x86_test_patches(void) {')
for va, n, neu in inreg:
    for k in range(n): print(f'    *(volatile uint8_t *)(uintptr_t)0x{va + k:x}u = 0x{neu[k]:02x};')
print('}')
print('typedef struct { const char *name; uint32_t crc; const uint32_t *entries; int nentries; const uint32_t *stops; int nstops; uint32_t r0, r1; int (*run)(x86_cpu *, uint32_t); int bad; uint32_t ok, mism, skipped, calls; int vleft; int nov; uint64_t vns; int lastnv, didv; uint32_t quiet; uint8_t *seen; int nblk; } region_t;')
print('static region_t regions[] = {')
for name, ranges, entries, crc in tab:
    nst = f'(int)(sizeof rg_{name}_stops / sizeof rg_{name}_stops[0])'
    print(f'    {{ "{name}", RG_{name.upper()}_CRC, rg_{name}_entries, (int)(sizeof rg_{name}_entries / sizeof rg_{name}_entries[0]), rg_{name}_stops, {nst}, 0x{ranges[0][0]:x}u, 0x{ranges[-1][1]:x}u, rg_{name}_run, 0, 0, 0, 0, 0, 300, {0 if name in HEAVY else 1}, 0, 0, 0, 0, rg_{name}_seen, (int)sizeof rg_{name}_seen }},')
print('};')
