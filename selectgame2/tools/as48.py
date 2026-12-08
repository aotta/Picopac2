#!/usr/bin/env python3
"""
Minimal Intel 8048 assembler, compatible with the subset of the AS (asw) syntax used by
the PicoPAC selectgame sources: labels with or without ':', equ, org, db, align,
include, cpu; numbers 0ffh / 255 / 'c'; expressions with + - * / & | ^ ~ << >> ( ).
Usage: as48.py source.asm out.bin --range 1024-3071
"""
import re, sys, os

REG = {f'r{i}': i for i in range(8)}

def build_table():
    t = {}
    def s(mn, ops, code, kind=None):  # kind: None, 'imm', 'addr11', 'addr8'
        t[(mn, ops)] = (code, kind)
    s('nop', '', 0x00); s('outl', 'bus,a', 0x02); s('add', 'a,#', 0x03, 'imm'); s('en', 'i', 0x05)
    s('dec', 'a', 0x07); s('ins', 'a,bus', 0x08); s('in', 'a,p1', 0x09); s('in', 'a,p2', 0x0A)
    for p in range(4):
        s('movd', f'a,p{4+p}', 0x0C+p); s('movd', f'p{4+p},a', 0x3C+p)
        s('orld', f'p{4+p},a', 0x8C+p); s('anld', f'p{4+p},a', 0x9C+p)
    for r in range(2):
        s('inc', f'@r{r}', 0x10+r); s('xch', f'a,@r{r}', 0x20+r); s('xchd', f'a,@r{r}', 0x30+r)
        s('orl', f'a,@r{r}', 0x40+r); s('anl', f'a,@r{r}', 0x50+r); s('add', f'a,@r{r}', 0x60+r)
        s('addc', f'a,@r{r}', 0x70+r); s('movx', f'a,@r{r}', 0x80+r); s('movx', f'@r{r},a', 0x90+r)
        s('mov', f'@r{r},a', 0xA0+r); s('mov', f'@r{r},#', 0xB0+r, 'imm'); s('xrl', f'a,@r{r}', 0xD0+r)
        s('mov', f'a,@r{r}', 0xF0+r)
    for r in range(8):
        s('inc', f'r{r}', 0x18+r); s('xch', f'a,r{r}', 0x28+r); s('orl', f'a,r{r}', 0x48+r)
        s('anl', f'a,r{r}', 0x58+r); s('add', f'a,r{r}', 0x68+r); s('addc', f'a,r{r}', 0x78+r)
        s('mov', f'r{r},a', 0xA8+r); s('mov', f'r{r},#', 0xB8+r, 'imm'); s('dec', f'r{r}', 0xC8+r)
        s('xrl', f'a,r{r}', 0xD8+r); s('djnz', f'r{r},', 0xE8+r, 'addr8'); s('mov', f'a,r{r}', 0xF8+r)
    s('jmp', '', 0x04, 'addr11'); s('call', '', 0x14, 'addr11')
    for b in range(8): s(f'jb{b}', '', 0x12 + b*0x20, 'addr8')
    s('addc', 'a,#', 0x13, 'imm'); s('dis', 'i', 0x15); s('jtf', '', 0x16, 'addr8'); s('inc', 'a', 0x17)
    s('mov', 'a,#', 0x23, 'imm'); s('en', 'tcnti', 0x25); s('jnt0', '', 0x26, 'addr8'); s('clr', 'a', 0x27)
    s('dis', 'tcnti', 0x35); s('jt0', '', 0x36, 'addr8'); s('cpl', 'a', 0x37); s('outl', 'p1,a', 0x39)
    s('outl', 'p2,a', 0x3A); s('mov', 'a,t', 0x42); s('orl', 'a,#', 0x43, 'imm'); s('strt', 'cnt', 0x45)
    s('jnt1', '', 0x46, 'addr8'); s('swap', 'a', 0x47); s('anl', 'a,#', 0x53, 'imm'); s('strt', 't', 0x55)
    s('jt1', '', 0x56, 'addr8'); s('da', 'a', 0x57); s('mov', 't,a', 0x62); s('stop', 'tcnt', 0x65)
    s('rrc', 'a', 0x67); s('ent0', 'clk', 0x75); s('jf1', '', 0x76, 'addr8'); s('rr', 'a', 0x77)
    s('ret', '', 0x83); s('clr', 'f0', 0x85); s('jni', '', 0x86, 'addr8'); s('orl', 'bus,#', 0x88, 'imm')
    s('orl', 'p1,#', 0x89, 'imm'); s('orl', 'p2,#', 0x8A, 'imm'); s('retr', '', 0x93); s('cpl', 'f0', 0x95)
    s('jnz', '', 0x96, 'addr8'); s('clr', 'c', 0x97); s('anl', 'bus,#', 0x98, 'imm'); s('anl', 'p1,#', 0x99, 'imm')
    s('anl', 'p2,#', 0x9A, 'imm'); s('movp', 'a,@a', 0xA3); s('clr', 'f1', 0xA5); s('cpl', 'c', 0xA7)
    s('jmpp', '@a', 0xB3); s('cpl', 'f1', 0xB5); s('jf0', '', 0xB6, 'addr8'); s('sel', 'rb0', 0xC5)
    s('jz', '', 0xC6, 'addr8'); s('mov', 'a,psw', 0xC7); s('xrl', 'a,#', 0xD3, 'imm'); s('sel', 'rb1', 0xD5)
    s('mov', 'psw,a', 0xD7); s('movp3', 'a,@a', 0xE3); s('sel', 'mb0', 0xE5); s('jnc', '', 0xE6, 'addr8')
    s('rl', 'a', 0xE7); s('sel', 'mb1', 0xF5); s('jc', '', 0xF6, 'addr8'); s('rlc', 'a', 0xF7)
    return t

TABLE = build_table()

def num(tok):
    tok = tok.strip()
    m = re.fullmatch(r"'(.)'", tok)
    if m: return ord(m.group(1))
    if re.fullmatch(r'[0-9][0-9a-fA-F]*[hH]', tok): return int(tok[:-1], 16)
    if re.fullmatch(r'\$[0-9a-fA-F]+', tok): return int(tok[1:], 16)
    if re.fullmatch(r'0[xX][0-9a-fA-F]+', tok): return int(tok, 16)
    if re.fullmatch(r'[01]+[bB]', tok): return int(tok[:-1], 2)
    if re.fullmatch(r'[0-9]+', tok): return int(tok)
    return None

class Asm:
    def __init__(self):
        self.sym = {}
        self.lines = []
        self.errors = []

    def load(self, path):
        base = os.path.dirname(path)
        for ln, raw in enumerate(open(path, encoding='latin-1').read().split('\n'), 1):
            line = raw.split(';', 1)[0].rstrip()
            m = re.match(r'\s*include\s+"([^"]+)"', line, re.I)
            if m:
                self.load(os.path.join(base, m.group(1)))
                continue
            self.lines.append((path, ln, line))

    def ev(self, expr, pc, final):
        e = expr.strip()

        def rep(m):
            t = m.group(0)
            v = num(t)
            if v is not None: return str(v)
            k = t.lower()
            if k in self.sym: return str(self.sym[k])
            if final: raise ValueError('undefined symbol ' + t)
            return '0'
        py = re.sub(r"'.'|[A-Za-z_.][A-Za-z0-9_.]*|[0-9][0-9a-fA-F]*[hHbB]?", rep, e)
        py = py.replace('~', '~')
        return int(eval(py, {}, {}))

    def assemble(self, rng=None):
        prev = None
        for passno in range(1, 9):
            final = passno >= 3 and prev == self.sym
            prev = dict(self.sym)
            pc = 0
            out = {}
            for path, ln, line in self.lines:
                if not line.strip(): continue
                try:
                    pc = self.do_line(line, pc, out, final)
                except Exception as ex:
                    if final: self.errors.append(f'{os.path.basename(path)}:{ln}: {ex}: {line.strip()}')
            if final: break
        self.out = out
        return out

    def do_line(self, line, pc, out, final):
        # label
        m = re.match(r'^([A-Za-z_][A-Za-z0-9_]*):?(\s+|$)(.*)', line)
        rest = line
        if m and not line[0].isspace():
            label = m.group(1)
            rest = m.group(3)
            m2 = re.match(r'\s*equ\s+(.*)', rest, re.I)
            if m2:
                self.sym[label.lower()] = self.ev(m2.group(1), pc, final)
                return pc
            self.sym[label.lower()] = pc
        rest = rest.strip()
        if not rest: return pc
        parts = rest.split(None, 1)
        mn = parts[0].lower()
        ops = parts[1].strip() if len(parts) > 1 else ''
        if mn == 'cpu': return pc
        if mn == 'mbsafe': self.mbsafe = True; return pc
        if mn == 'org': return self.ev(ops, pc, final)
        if mn == 'align':
            a = self.ev(ops, pc, final)
            return (pc + a - 1) // a * a
        if mn in ('db', 'byt', 'byte'):
            for item in split_args(ops):
                if item.startswith('"'):
                    for ch in item[1:-1]: out[pc] = ord(ch); pc += 1
                else:
                    if final and pc in out: raise ValueError(f'overlapping data at {pc:04X}')
                    out[pc] = self.ev(item, pc, final) & 0xFF; pc += 1
            return pc
        return self.instr(mn, ops, pc, out, final)

    def instr(self, mn, ops, pc, out, final):
        if final and pc in out:
            raise ValueError(f'overlapping code at {pc:04X}')
        o = re.sub(r'\s+', '', ops)
        ol = o.lower()
        # generic forms
        cand = []
        if (mn, ol) in TABLE: cand.append((ol, None))
        m = re.match(r'^(.*?#)(.*)$', ol)
        if m and (mn, m.group(1)) in TABLE: cand.append((m.group(1), o[len(m.group(1)):]))
        m = re.match(r'^(r[0-7],)(.*)$', ol)
        if m and (mn, m.group(1)) in TABLE: cand.append((m.group(1), o[3:]))
        if (mn, '') in TABLE and ol: cand.append(('', o))
        if not cand: raise ValueError(f'unknown instruction {mn} {ops}')
        key, arg = cand[0]
        code, kind = TABLE[(mn, key)]
        if kind is None:
            out[pc] = code; return pc + 1
        v = self.ev(arg, pc, final)
        if kind == 'imm':
            out[pc] = code; out[pc + 1] = v & 0xFF; return pc + 2
        if kind == 'addr11':
            tb, pb = (v >> 11) & 1, (pc >> 11) & 1
            if getattr(self, 'mbsafe', False):
                need = tb == 1 or pb == 1
            else:
                need = tb != pb              # AS auto SEL MBx
            if need:
                out[pc] = 0xF5 if tb else 0xE5; pc += 1
            out[pc] = code | ((v >> 3) & 0xE0); out[pc + 1] = v & 0xFF
            return pc + 2
        if kind == 'addr8':
            if final and ((pc + 1) & 0xF00) != (v & 0xF00):
                raise ValueError(f'jump target {v:03X} not in page of {pc:03X}')
            out[pc] = code; out[pc + 1] = v & 0xFF; return pc + 2

def split_args(s):
    res, cur, q = [], '', False
    for ch in s:
        if ch == '"': q = not q
        if ch == ',' and not q: res.append(cur.strip()); cur = ''
        else: cur += ch
    if cur.strip(): res.append(cur.strip())
    return res

def main():
    src, outp = sys.argv[1], sys.argv[2]
    lo, hi = 1024, 3071
    if '--range' in sys.argv:
        lo, hi = map(int, sys.argv[sys.argv.index('--range') + 1].split('-'))
    a = Asm(); a.load(src); out = a.assemble()
    if a.errors:
        for e in a.errors: print('ERROR', e)
        sys.exit(1)
    data = bytearray([0xFF] * (hi - lo + 1))
    for adr, b in out.items():
        if lo <= adr <= hi: data[adr - lo] = b
        else: print(f'warning: byte at {adr:04X} outside range')
    open(outp, 'wb').write(data)
    if '--sym' in sys.argv:
        for k, v in sorted(a.sym.items(), key=lambda x: x[1]): print(f'{v:04X} {k}')

if __name__ == '__main__':
    main()
