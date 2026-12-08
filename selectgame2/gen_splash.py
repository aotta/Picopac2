#!/usr/bin/env python3
"""Generates splash.asm (file bank 0 of the PicoPAC 2 menu): the PICOPAC 2 title.

Title: block letters (3x5 font) built from the full-block character 2Fh. Every
font row is a 6-line stripe: the quads show only rows 4-6 of the character
(pointer start = char*8+4), so the 16 quad cells can be re-programmed for the
next font row 6 lines later. Empty cells point at rows 4-6 of character 28h
('-'), which are blank; both pointers keep bit 8 = 1 while Y <= 136, so only
the 16 pointer registers (2 distinct values per row) and the 4 quad Y change
between stripes: ~100 CPU cycles, about 4 lines.
"""
import sys

FONT = {
    'P': ["###", "#.#", "###", "#..", "#.."],
    'I': ["###", ".#.", ".#.", ".#.", "###"],
    'C': ["###", "#..", "#..", "#..", "###"],
    'O': ["###", "#.#", "#.#", "#.#", "###"],
    'A': ["###", "#.#", "###", "#.#", "#.#"],
    '2': ["###", "..#", "###", "#..", "###"],
    ' ': ["."] * 5,
}

BLOCK, EMPTY = 0x2F, 0x28
STRIPE_ROW = 4              # first char row shown -> rows 4..6 = 6 lines
PITCH = 12
CPL_NTSC = 22.7             # CPU cycles per scanline (PAL 25.2)

# screen column (0..15) -> (quad, char) register base
COLREG = [0x42, 0x52, 0x46, 0x56, 0x4A, 0x5A, 0x4E, 0x5E,
          0x62, 0x72, 0x66, 0x76, 0x6A, 0x7A, 0x6E, 0x7E]

VP = {c: v for c, v in zip("0123456789", range(10))}
VP.update({' ': 0x0C, 'A': 0x20, 'B': 0x25, 'C': 0x23, 'D': 0x1A, 'E': 0x12, 'F': 0x1B,
           'G': 0x1C, 'H': 0x1D, 'I': 0x16, 'J': 0x1E, 'K': 0x1F, 'L': 0x0E, 'M': 0x26,
           'N': 0x2D, 'O': 0x17, 'P': 0x0F, 'Q': 0x18, 'R': 0x13, 'S': 0x19, 'T': 0x14,
           'U': 0x15, 'V': 0x24, 'W': 0x11, 'X': 0x22, 'Y': 0x2C, 'Z': 0x21, '.': 0x27,
           '-': 0x28, '/': 0x2E})


def word_cells(text, letter_base):
    """-> (5 rows of 16 cells: letter index or None, width)"""
    cols = []                      # per column: letter index or None, and font col
    first = True
    for i, ch in enumerate(text):
        if ch == ' ':
            cols.append((None, None))
            continue
        if not first:
            cols.append((None, None))           # 1 column gap
        first = False
        for c in range(3):
            cols.append((letter_base, (ch, c)))
        letter_base += 1
    width = len(cols)
    assert width <= 16, (text, width)
    rows = []
    for r in range(5):
        cells = []
        for (L, fc) in cols:
            if L is None:
                cells.append(None)
            else:
                ch, c = fc
                cells.append(L if FONT[ch][r][c] == '#' else None)
        cells += [None] * (16 - len(cells))
        rows.append(cells)
    return rows, width, letter_base


class Gen:
    def __init__(self):
        self.lines = []
        self.cyc = 0
        self.a = None              # known accumulator value
        self.pairs = []

    def emit(self, s, cycles):
        self.lines.append('\t' + s)
        self.cyc += cycles

    def wr(self, addr, val):
        self.pairs.append((addr, val))
        if self.a != val:
            self.emit(f'mov\ta,#0{val:02x}h', 2)
            self.a = val
        self.emit(f'mov\tr0,#0{addr:02x}h', 2)
        self.emit('movx\t@r0,a', 2)

    def wr_ram(self, addr, ramaddr):
        self.emit(f'mov\tr1,#0{ramaddr:02x}h', 2)
        self.emit('mov\ta,@r1', 1)
        self.a = None
        self.emit(f'mov\tr0,#0{addr:02x}h', 2)
        self.emit('movx\t@r0,a', 2)

    def comment(self, s):
        self.lines.append('; ' + s)


def ptr9(start, y):
    return (start - (y >> 1)) & 0x1FF


def main(out):
    g = Gen()
    w1, wid1, nl = word_cells("PICO", 0)
    w2, wid2, nl = word_cells("PAC 2", nl)
    assert nl == 8
    centre = 85
    X1 = centre - wid1 * 4
    X2 = centre - wid2 * 4
    Y1, Y2 = 20, 88
    credits = "BY A. OTTAVIANI"
    XC = centre - len(credits) * 4
    YC = 160
    CTRL_ON, CTRL_OFF = 0x2A, 0x0A

    def quadX(x):
        for q in range(4):
            g.wr(0x41 + 16 * q, (x + (8 if q & 1 else 0) + (64 if q & 2 else 0)) & 0xFF)

    def quadY(y):
        g.emit(f'mov\ta,#0{y:02x}h', 2); g.a = y
        for q in range(4):
            g.emit(f'mov\tr0,#0{0x40 + 16 * q:02x}h', 2)
            g.emit('movx\t@r0,a', 2)

    def stripe_ptrs(cells, y):
        pb, pe = ptr9(BLOCK * 8 + STRIPE_ROW, y), ptr9(EMPTY * 8 + STRIPE_ROW, y)
        assert pb >> 8 == 1 and pe >> 8 == 1, y          # bit 8 stays 1 (y <= 136)
        blk = [i for i in range(16) if cells[i] is not None]
        emp = [i for i in range(16) if cells[i] is None]
        for val, lst in ((pb & 0xFF, blk), (pe & 0xFF, emp)):
            if not lst:
                continue
            g.emit(f'mov\ta,#0{val:02x}h', 2); g.a = val
            for i in lst:
                g.emit(f'mov\tr0,#0{COLREG[i]:02x}h', 2)
                g.emit('movx\t@r0,a', 2)

    def stripe_cols(cells):
        for i in range(16):
            if cells[i] is None:
                g.wr(COLREG[i] + 1, 0x01)
            else:
                g.wr_ram(COLREG[i] + 1, 0x20 + cells[i])

    def ctrl(v):
        g.wr(0xA0, v)

    def poll(target):
        g.emit(f'mov\tr7,#0{(256 - target) & 0xFF:02x}h', 2)
        g.emit('call\t' + ('polla' if '@SPLIT@' not in g.lines else 'poll'), 5)               # sel mb1 + call + loop exit + ret ~
        g.a = None

    windows = []

    def window(name, target, ystart):
        windows.append((name, g.cyc, target, ystart))

    g.comment('frame: called in vblank with the VDC selected')
    g.lines.append('rows')
    ctrl(CTRL_OFF)
    quadX(X1)
    quadY(Y1)
    stripe_ptrs(w1[0], Y1)
    stripe_cols(w1[0])
    ctrl(CTRL_ON)
    g.lines.append('\tmov\tr1,#0a5h')
    g.lines.append('\tmov\tr0,#0a4h')
    g.lines.append('\tmov\tr6,#0')
    g.lines.append('\tmov\tr5,#4')
    g.lines.append('rsync\tmovx\ta,@r1')
    g.lines.append('\tmovx\ta,@r0')
    g.lines.append('\tjb7\trsyncb')
    g.lines.append('\tjmp\trsyncok')
    g.lines.append('rsyncb\tdjnz\tr6,rsync')
    g.lines.append('\tdjnz\tr5,rsync')
    g.lines.append('rsyncok')
    prev_end = Y1 + 6
    for word, (rows, X, Y0) in enumerate(((w1, X1, Y1), (w2, X2, Y2))):
        if word == 1:
            g.emit('jmp\trows_b', 3)
            g.lines.append('')
            g.lines.append('polla\tmov\tr1,#0a5h')
            g.lines.append('\tmov\tr0,#0a4h')
            g.lines.append('\tmov\tr6,#0')
            g.lines.append('pla\tmovx\ta,@r1')
            g.lines.append('\tmovx\ta,@r0')
            g.lines.append('\tadd\ta,r7')
            g.lines.append('\tjc\tplax')
            g.lines.append('\tdjnz\tr6,pla')
            g.lines.append('plax\tret')
            g.lines.append('@SPLIT@')
            g.lines.append('rows_b')
        for r in range(5):
            if word == 0 and r == 0:
                continue
            y = Y0 + r * PITCH
            poll(prev_end)
            c0 = g.cyc
            ctrl(CTRL_OFF)
            if r == 0:
                quadX(X)
            quadY(y)
            stripe_ptrs(rows[r], y)
            if r == 0:
                stripe_cols(rows[r])
            ctrl(CTRL_ON)
            windows.append((f'word{word + 1} row{r}', g.cyc - c0, y - prev_end))
            prev_end = y + 6
    # credits: normal characters, 7 rows
    poll(prev_end)
    c0 = g.cyc
    ctrl(CTRL_OFF)
    quadX(XC)
    quadY(YC)
    txt = credits.ljust(16)
    for i, ch in enumerate(txt):
        p = ptr9(VP[ch] * 8, YC)
        g.wr(COLREG[i], p & 0xFF)
        g.wr(COLREG[i] + 1, (7 << 1) | (p >> 8))
    ctrl(CTRL_ON)
    windows.append(('credits', g.cyc - c0, YC - prev_end))
    g.lines.append('\tsel\tmb0')
    g.lines.append('\tret')
    g.lines.append('')
    g.lines.append('poll\tmov\tr1,#0a5h')
    g.lines.append('\tmov\tr0,#0a4h')
    g.lines.append('\tmov\tr6,#0')
    g.lines.append('pl\tmovx\ta,@r1')
    g.lines.append('\tmovx\ta,@r0')
    g.lines.append('\tadd\ta,r7')
    g.lines.append('\tjc\tplx')
    g.lines.append('\tdjnz\tr6,pl')
    g.lines.append('plx\tret')
    rows_code = '\n'.join(g.lines)
    rows_a, rows_b = rows_code.split('@SPLIT@')

    # static objects: "(C) 2026" line = sprites ( ) + chars C 2 0 2 6
    YL = 184
    line2 = "(C) 2026"
    XL = centre - len(line2) * 4
    st = Gen()
    ch_i = 0
    spr_i = 0
    SPR = {'(': [0x30, 0x18, 0x0C, 0x0C, 0x0C, 0x18, 0x30, 0x00],
           ')': [0x0C, 0x18, 0x30, 0x30, 0x30, 0x18, 0x0C, 0x00]}
    for i, ch in enumerate(line2):
        x = XL + 8 * i
        if ch == ' ':
            continue
        if ch in SPR:
            base = 4 * spr_i
            st.wr(base + 0, YL)
            st.wr(base + 1, x)
            st.wr(base + 2, 7 << 3)
            for r, b in enumerate(SPR[ch]):
                st.wr(0x80 + 8 * spr_i + r, b)
            spr_i += 1
        else:
            base = 0x10 + 4 * ch_i
            p = ptr9(VP[ch] * 8, YL)
            st.wr(base + 0, YL)
            st.wr(base + 1, x)
            st.wr(base + 2, p & 0xFF)
            st.wr(base + 3, (7 << 1) | (p >> 8))
            ch_i += 1
    # grid: one horizontal bar under the title (grid row 5 = y 144), columns 1..7
    for i in range(9):
        st.wr(0xC0 + i, 0x20 if 1 <= i <= 7 else 0)
        st.wr(0xD0 + i, 0)
    for i in range(10):
        st.wr(0xE0 + i, 0)
    pairs = []
    for i in range(0, len(st.lines) - 1):
        pass
    static_code = 'static_tab\n' + '\n'.join(f'\tdb\t0{a:02x}h,0{v:02x}h' for a, v in st.pairs) + '\n\tdb\t0ffh'

    for w in windows:
        name, cyc, lines = w
        need = cyc / CPL_NTSC
        print(f'{name:14s} {cyc:4d} cycles = {need:4.1f} NTSC lines, window {lines} lines',
              file=sys.stderr)
        assert need + 0.6 < lines, name

    src = open('splash_tpl.asm').read()
    src = src.replace(';@ROWS_A@', rows_a).replace(';@ROWS_B@', rows_b).replace(';@STATIC@', static_code)
    src = src.replace('@CTRL_ON@', f'0{CTRL_ON:02x}h').replace('@CTRL_OFF@', f'0{CTRL_OFF:02x}h')
    open(out, 'w').write(src)


if __name__ == '__main__':
    main(sys.argv[1] if len(sys.argv) > 1 else 'splash.asm')
