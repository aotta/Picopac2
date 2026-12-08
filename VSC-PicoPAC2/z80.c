/*
//  PicoPAC2 - Compact Z80 interpreter for the C7010 / C7420 module emulation
//
//  Documented behaviour is implemented completely (flags included);
//  undocumented X/Y flag bits are approximated, which is irrelevant for
//  the Chess chess program and the C7420 BASIC.
//  Timing is instruction-accurate (T-states per instruction), good enough
//  for speed throttling and for the cassette routines.
*/
#pragma GCC optimize ("O2")

#include <string.h>
#include "z80.h"

#if defined(Z80_IN_RAM) || (defined(PICO_ON_DEVICE) && PICO_ON_DEVICE)
#include "pico/platform.h"
#define Z80_FN(f) __not_in_flash_func(f)
#else
#define Z80_FN(f) f
#endif

uint8_t *z80_rmap[64];
uint8_t *z80_wmap[64];

#define FC 0x01
#define FN 0x02
#define FP 0x04
#define FV 0x04
#define FX 0x08
#define FH 0x10
#define FY 0x20
#define FZ 0x40
#define FS 0x80

static uint8_t SZ[256];     // S, Z, X, Y
static uint8_t SZP[256];    // S, Z, X, Y, P

static uint8_t cc_op[256] = {
     4,10, 7, 6, 4, 4, 7, 4, 4,11, 7, 6, 4, 4, 7, 4,
     8,10, 7, 6, 4, 4, 7, 4,12,11, 7, 6, 4, 4, 7, 4,
     7,10,16, 6, 4, 4, 7, 4, 7,11,16, 6, 4, 4, 7, 4,
     7,10,13, 6,11,11,10, 4, 7,11,13, 6, 4, 4, 7, 4,
     4, 4, 4, 4, 4, 4, 7, 4, 4, 4, 4, 4, 4, 4, 7, 4,
     4, 4, 4, 4, 4, 4, 7, 4, 4, 4, 4, 4, 4, 4, 7, 4,
     4, 4, 4, 4, 4, 4, 7, 4, 4, 4, 4, 4, 4, 4, 7, 4,
     7, 7, 7, 7, 7, 7, 4, 7, 4, 4, 4, 4, 4, 4, 7, 4,
     4, 4, 4, 4, 4, 4, 7, 4, 4, 4, 4, 4, 4, 4, 7, 4,
     4, 4, 4, 4, 4, 4, 7, 4, 4, 4, 4, 4, 4, 4, 7, 4,
     4, 4, 4, 4, 4, 4, 7, 4, 4, 4, 4, 4, 4, 4, 7, 4,
     4, 4, 4, 4, 4, 4, 7, 4, 4, 4, 4, 4, 4, 4, 7, 4,
     5,10,10,10,10,11, 7,11, 5,10,10, 0,10,17, 7,11,
     5,10,10,11,10,11, 7,11, 5, 4,10,11,10, 0, 7,11,
     5,10,10,19,10,11, 7,11, 5, 4,10, 4,10, 0, 7,11,
     5,10,10, 4,10,11, 7,11, 5, 6,10, 4,10, 0, 7,11
};

// ---------------------------------------------------------------- memory

static inline uint8_t RD(uint16_t a) { return z80_rmap[a >> 10][a & 1023]; }
static inline void WR(uint16_t a, uint8_t v) { uint8_t *p = z80_wmap[a >> 10]; if (p) p[a & 1023] = v; }
static inline uint16_t RD16(uint16_t a) { return RD(a) | (RD((uint16_t)(a + 1)) << 8); }
static inline void WR16(uint16_t a, uint16_t v) { WR(a, v & 0xff); WR((uint16_t)(a + 1), v >> 8); }

#define A   z->af.b.h
#define F   z->af.b.l
#define B   z->bc.b.h
#define C   z->bc.b.l
#define D   z->de.b.h
#define E   z->de.b.l
#define H   z->hl.b.h
#define L   z->hl.b.l
#define BC  z->bc.w
#define DE  z->de.w
#define HL  z->hl.w
#define SP  z->sp
#define PC  z->pc

static inline uint8_t FETCH(z80_t *z) { return RD(z->pc++); }
static inline uint16_t FETCH16(z80_t *z) { uint16_t v = RD16(z->pc); z->pc += 2; return v; }
static inline void PUSH(z80_t *z, uint16_t v) { z->sp -= 2; WR16(z->sp, v); }
static inline uint16_t POP(z80_t *z) { uint16_t v = RD16(z->sp); z->sp += 2; return v; }

// ---------------------------------------------------------------- ALU

static inline void add8(z80_t *z, uint8_t v, int carry) {
    unsigned r = A + v + carry;
    F = SZ[r & 0xff] | ((A ^ v ^ r) & FH) | (((A ^ ~v) & (A ^ r) & 0x80) >> 5) | ((r >> 8) & FC);
    A = (uint8_t)r;
}
static inline uint8_t sub8f(z80_t *z, uint8_t v, int carry) {   // returns result, sets F
    unsigned r = A - v - carry;
    F = (SZ[r & 0xff] & ~(FX | FY)) | ((r & 0xff) & (FX | FY)) | FN | ((A ^ v ^ r) & FH) |
        (((A ^ v) & (A ^ r) & 0x80) >> 5) | ((r >> 8) & FC);
    return (uint8_t)r;
}
static inline void alu(z80_t *z, int op, uint8_t v) {
    switch (op) {
        case 0: add8(z, v, 0); break;
        case 1: add8(z, v, F & FC); break;
        case 2: A = sub8f(z, v, 0); break;
        case 3: A = sub8f(z, v, F & FC); break;
        case 4: A &= v; F = SZP[A] | FH; break;
        case 5: A ^= v; F = SZP[A]; break;
        case 6: A |= v; F = SZP[A]; break;
        case 7: sub8f(z, v, 0); F = (F & ~(FX | FY)) | (v & (FX | FY)); break;
    }
}
static inline uint8_t inc8(z80_t *z, uint8_t v) {
    uint8_t r = v + 1;
    F = (F & FC) | SZ[r] | ((r & 0x0f) == 0 ? FH : 0) | (r == 0x80 ? FV : 0);
    return r;
}
static inline uint8_t dec8(z80_t *z, uint8_t v) {
    uint8_t r = v - 1;
    F = (F & FC) | FN | SZ[r] | ((r & 0x0f) == 0x0f ? FH : 0) | (r == 0x7f ? FV : 0);
    return r;
}
static inline uint16_t add16(z80_t *z, uint16_t a, uint16_t b) {
    uint32_t r = a + b;
    F = (F & (FS | FZ | FV)) | (((a ^ b ^ r) >> 8) & FH) | ((r >> 16) & FC) | ((r >> 8) & (FX | FY));
    return (uint16_t)r;
}
static inline void adc16(z80_t *z, uint16_t b) {
    uint16_t a = HL;
    uint32_t r = a + b + (F & FC);
    F = ((r >> 8) & (FS | FX | FY)) | ((r & 0xffff) ? 0 : FZ) | (((a ^ b ^ r) >> 8) & FH) |
        (((a ^ ~b) & (a ^ r) & 0x8000) >> 13) | ((r >> 16) & FC);
    HL = (uint16_t)r;
}
static inline void sbc16(z80_t *z, uint16_t b) {
    uint16_t a = HL;
    uint32_t r = a - b - (F & FC);
    F = ((r >> 8) & (FS | FX | FY)) | ((r & 0xffff) ? 0 : FZ) | (((a ^ b ^ r) >> 8) & FH) |
        (((a ^ b) & (a ^ r) & 0x8000) >> 13) | ((r >> 16) & FC) | FN;
    HL = (uint16_t)r;
}
static inline uint8_t rot(z80_t *z, int op, uint8_t v) {   // CB rotates / shifts
    uint8_t r, c;
    switch (op) {
        case 0: c = v >> 7; r = (v << 1) | c; break;                 // RLC
        case 1: c = v & 1;  r = (v >> 1) | (c << 7); break;          // RRC
        case 2: c = v >> 7; r = (v << 1) | (F & FC); break;          // RL
        case 3: c = v & 1;  r = (v >> 1) | ((F & FC) << 7); break;   // RR
        case 4: c = v >> 7; r = v << 1; break;                       // SLA
        case 5: c = v & 1;  r = (v >> 1) | (v & 0x80); break;        // SRA
        case 6: c = v >> 7; r = (v << 1) | 1; break;                 // SLL (undoc)
        default: c = v & 1; r = v >> 1; break;                       // SRL
    }
    F = SZP[r] | c;
    return r;
}
static inline void daa(z80_t *z) {
    uint8_t a = A, corr = 0, c = F & FC;
    if ((F & FH) || (a & 0x0f) > 9) corr |= 0x06;
    if (c || a > 0x99) { corr |= 0x60; c = FC; }
    uint8_t r = (F & FN) ? a - corr : a + corr;
    F = (F & FN) | SZP[r] | c | ((a ^ r) & FH);
    A = r;
}
static inline int cond(z80_t *z, int cc) {
    switch (cc) {
        case 0: return !(F & FZ);
        case 1: return F & FZ;
        case 2: return !(F & FC);
        case 3: return F & FC;
        case 4: return !(F & FP);
        case 5: return F & FP;
        case 6: return !(F & FS);
        default: return F & FS;
    }
}

// ---------------------------------------------------------------- register helpers

// idx: 0 = HL, 1 = IX, 2 = IY
static inline z80_pair *idxreg(z80_t *z, int idx) { return idx == 0 ? &z->hl : (idx == 1 ? &z->ix : &z->iy); }

// 8 bit register by code (no (HL) handling: n != 6)
static inline uint8_t getr(z80_t *z, int n, int idx) {
    switch (n) {
        case 0: return B; case 1: return C; case 2: return D; case 3: return E;
        case 4: return idxreg(z, idx)->b.h;
        case 5: return idxreg(z, idx)->b.l;
        default: return A;
    }
}
static inline void setr(z80_t *z, int n, int idx, uint8_t v) {
    switch (n) {
        case 0: B = v; break; case 1: C = v; break; case 2: D = v; break; case 3: E = v; break;
        case 4: idxreg(z, idx)->b.h = v; break;
        case 5: idxreg(z, idx)->b.l = v; break;
        default: A = v; break;
    }
}
// address of (HL) / (IX+d) / (IY+d); fetches d when needed
static inline uint16_t memaddr(z80_t *z, int idx) {
    if (idx == 0) return HL;
    int8_t d = (int8_t)FETCH(z);
    return (uint16_t)(idxreg(z, idx)->w + d);
}
static inline uint16_t getrp(z80_t *z, int p, int idx) {   // BC DE HL SP
    switch (p) { case 0: return BC; case 1: return DE; case 2: return idxreg(z, idx)->w; default: return SP; }
}
static inline void setrp(z80_t *z, int p, int idx, uint16_t v) {
    switch (p) { case 0: BC = v; break; case 1: DE = v; break; case 2: idxreg(z, idx)->w = v; break; default: SP = v; break; }
}

// ---------------------------------------------------------------- CB / DDCB

static int Z80_FN(exec_cb)(z80_t *z, int idx) {
    uint16_t addr = 0;
    uint8_t op, v;
    int n, cyc;
    if (idx) { addr = memaddr(z, idx); op = FETCH(z); n = 6; }
    else { op = FETCH(z); n = op & 7; if (n == 6) addr = HL; z->r++; }
    v = (n == 6) ? RD(addr) : getr(z, n, 0);
    int y = (op >> 3) & 7;
    switch (op >> 6) {
        case 0: v = rot(z, y, v); break;
        case 1: {   // BIT
            uint8_t t = v & (1 << y);
            F = (F & FC) | FH | (t ? (t & FS) : (FZ | FP)) | (((n == 6) ? (addr >> 8) : v) & (FX | FY));
            if (idx) return 20;
            return (n == 6) ? 12 : 8;
        }
        case 2: v &= ~(1 << y); break;
        case 3: v |= (1 << y); break;
    }
    if (n == 6) {
        WR(addr, v);
        if (idx && (op & 7) != 6) setr(z, op & 7, 0, v);   // undocumented copy to register
        cyc = idx ? 23 : 15;
    } else {
        setr(z, n, 0, v);
        cyc = 8;
    }
    return cyc;
}

// ---------------------------------------------------------------- ED

static int Z80_FN(exec_ed)(z80_t *z) {
    uint8_t op = FETCH(z);
    z->r++;
    uint8_t v;
    uint16_t nn;
    switch (op) {
        // IN r,(C)
        case 0x40: case 0x48: case 0x50: case 0x58: case 0x60: case 0x68: case 0x70: case 0x78:
            v = z80_in(BC);
            F = (F & FC) | SZP[v];
            if (op != 0x70) setr(z, (op >> 3) & 7, 0, v);
            return 12;
        // OUT (C),r
        case 0x41: case 0x49: case 0x51: case 0x59: case 0x61: case 0x69: case 0x71: case 0x79:
            z80_out(BC, op == 0x71 ? 0 : getr(z, (op >> 3) & 7, 0));
            return 12;
        case 0x42: case 0x52: case 0x62: case 0x72: sbc16(z, getrp(z, (op >> 4) & 3, 0)); return 15;
        case 0x4a: case 0x5a: case 0x6a: case 0x7a: adc16(z, getrp(z, (op >> 4) & 3, 0)); return 15;
        case 0x43: case 0x53: case 0x63: case 0x73: nn = FETCH16(z); WR16(nn, getrp(z, (op >> 4) & 3, 0)); return 20;
        case 0x4b: case 0x5b: case 0x6b: case 0x7b: nn = FETCH16(z); setrp(z, (op >> 4) & 3, 0, RD16(nn)); return 20;
        case 0x44: case 0x4c: case 0x54: case 0x5c: case 0x64: case 0x6c: case 0x74: case 0x7c:
            v = A; A = 0; A = sub8f(z, v, 0); return 8;   // NEG
        case 0x45: case 0x55: case 0x65: case 0x75:   // RETN
        case 0x4d: case 0x5d: case 0x6d: case 0x7d:   // RETI
            z->iff1 = z->iff2; PC = POP(z); return 14;
        case 0x46: case 0x4e: case 0x66: case 0x6e: z->im = 0; return 8;
        case 0x56: case 0x76: z->im = 1; return 8;
        case 0x5e: case 0x7e: z->im = 2; return 8;
        case 0x47: z->i = A; return 9;
        case 0x4f: z->r = A; return 9;
        case 0x57: A = z->i; F = (F & FC) | SZ[A] | (z->iff2 ? FP : 0); return 9;
        case 0x5f: A = (z->r & 0x7f) | (z->r & 0x80); F = (F & FC) | SZ[A] | (z->iff2 ? FP : 0); return 9;
        case 0x67: {   // RRD
            uint8_t m = RD(HL);
            WR(HL, (A << 4) | (m >> 4));
            A = (A & 0xf0) | (m & 0x0f);
            F = (F & FC) | SZP[A];
            return 18;
        }
        case 0x6f: {   // RLD
            uint8_t m = RD(HL);
            WR(HL, (m << 4) | (A & 0x0f));
            A = (A & 0xf0) | (m >> 4);
            F = (F & FC) | SZP[A];
            return 18;
        }
        // block transfer
        case 0xa0: case 0xa8: case 0xb0: case 0xb8: {   // LDI LDD LDIR LDDR
            v = RD(HL);
            WR(DE, v);
            if (op & 8) { HL--; DE--; } else { HL++; DE++; }
            BC--;
            uint8_t n = v + A;
            F = (F & (FS | FZ | FC)) | (BC ? FV : 0) | (n & FX) | ((n << 4) & FY);
            if ((op & 0x10) && BC) { PC -= 2; return 21; }
            return 16;
        }
        case 0xa1: case 0xa9: case 0xb1: case 0xb9: {   // CPI CPD CPIR CPDR
            v = RD(HL);
            uint8_t r = A - v;
            if (op & 8) HL--; else HL++;
            BC--;
            F = (F & FC) | FN | (SZ[r] & (FS | FZ)) | ((A ^ v ^ r) & FH) | (BC ? FV : 0);
            uint8_t n = r - ((F & FH) ? 1 : 0);
            F |= (n & FX) | ((n << 4) & FY);
            if ((op & 0x10) && BC && r) { PC -= 2; return 21; }
            return 16;
        }
        case 0xa2: case 0xaa: case 0xb2: case 0xba:   // INI IND INIR INDR
            v = z80_in(BC);
            WR(HL, v);
            if (op & 8) HL--; else HL++;
            B--;
            F = SZ[B] | FN;
            if ((op & 0x10) && B) { PC -= 2; return 21; }
            return 16;
        case 0xa3: case 0xab: case 0xb3: case 0xbb:   // OUTI OUTD OTIR OTDR
            v = RD(HL);
            B--;
            z80_out(BC, v);
            if (op & 8) HL--; else HL++;
            F = SZ[B] | FN;
            if ((op & 0x10) && B) { PC -= 2; return 21; }
            return 16;
        default:
            return 8;   // undefined ED = 2 x NOP
    }
}

// ---------------------------------------------------------------- main opcodes

static int Z80_FN(exec_op)(z80_t *z, uint8_t op, int idx) {
    int cyc = cc_op[op] + (idx ? 4 : 0);
    uint16_t nn, addr;
    uint8_t v;
    z80_pair *xr = idxreg(z, idx);

    // ---- 0x40..0x7f : LD r,r' / HALT
    if ((op & 0xc0) == 0x40) {
        if (op == 0x76) { z->halted = 1; return 4; }
        int dst = (op >> 3) & 7, src = op & 7;
        if (src == 6) { addr = memaddr(z, idx); setr(z, dst, 0, RD(addr)); return idx ? 19 : 7; }
        if (dst == 6) { addr = memaddr(z, idx); WR(addr, getr(z, src, 0)); return idx ? 19 : 7; }
        setr(z, dst, idx, getr(z, src, idx));
        return cyc;
    }
    // ---- 0x80..0xbf : ALU A,r
    if ((op & 0xc0) == 0x80) {
        int src = op & 7;
        if (src == 6) { addr = memaddr(z, idx); v = RD(addr); if (idx) cyc = 19; }
        else v = getr(z, src, idx);
        alu(z, (op >> 3) & 7, v);
        return cyc;
    }

    switch (op) {
        case 0x00: break;
        // LD rp,nn
        case 0x01: case 0x11: case 0x21: case 0x31: setrp(z, op >> 4, idx, FETCH16(z)); break;
        // ADD HL,rp
        case 0x09: case 0x19: case 0x29: case 0x39: xr->w = add16(z, xr->w, getrp(z, op >> 4, idx)); break;
        // INC/DEC rp
        case 0x03: case 0x13: case 0x23: case 0x33: setrp(z, op >> 4, idx, getrp(z, op >> 4, idx) + 1); break;
        case 0x0b: case 0x1b: case 0x2b: case 0x3b: setrp(z, op >> 4, idx, getrp(z, op >> 4, idx) - 1); break;
        // INC/DEC r
        case 0x04: case 0x0c: case 0x14: case 0x1c: case 0x24: case 0x2c: case 0x3c:
            setr(z, op >> 3, idx, inc8(z, getr(z, op >> 3, idx))); break;
        case 0x05: case 0x0d: case 0x15: case 0x1d: case 0x25: case 0x2d: case 0x3d:
            setr(z, op >> 3, idx, dec8(z, getr(z, op >> 3, idx))); break;
        case 0x34: addr = memaddr(z, idx); WR(addr, inc8(z, RD(addr))); if (idx) cyc = 23; break;
        case 0x35: addr = memaddr(z, idx); WR(addr, dec8(z, RD(addr))); if (idx) cyc = 23; break;
        // LD r,n
        case 0x06: case 0x0e: case 0x16: case 0x1e: case 0x26: case 0x2e: case 0x3e:
            setr(z, op >> 3, idx, FETCH(z)); break;
        case 0x36: addr = memaddr(z, idx); WR(addr, FETCH(z)); if (idx) cyc = 19; break;
        // LD (BC)/(DE),A and back
        case 0x02: WR(BC, A); break;
        case 0x12: WR(DE, A); break;
        case 0x0a: A = RD(BC); break;
        case 0x1a: A = RD(DE); break;
        case 0x22: nn = FETCH16(z); WR16(nn, xr->w); break;
        case 0x2a: nn = FETCH16(z); xr->w = RD16(nn); break;
        case 0x32: nn = FETCH16(z); WR(nn, A); break;
        case 0x3a: nn = FETCH16(z); A = RD(nn); break;
        // rotates on A
        case 0x07: A = (A << 1) | (A >> 7); F = (F & (FS | FZ | FP)) | (A & (FX | FY | FC)); break;
        case 0x0f: F = (F & (FS | FZ | FP)) | (A & FC); A = (A >> 1) | (A << 7); F |= A & (FX | FY); break;
        case 0x17: { uint8_t c = A >> 7; A = (A << 1) | (F & FC); F = (F & (FS | FZ | FP)) | (A & (FX | FY)) | c; break; }
        case 0x1f: { uint8_t c = A & 1; A = (A >> 1) | ((F & FC) << 7); F = (F & (FS | FZ | FP)) | (A & (FX | FY)) | c; break; }
        case 0x08: { uint16_t t = z->af.w; z->af.w = z->af2; z->af2 = t; break; }
        case 0x10: B--; if (B) { int8_t d = (int8_t)FETCH(z); PC += d; cyc += 5; } else PC++; break;   // DJNZ
        case 0x18: { int8_t d = (int8_t)FETCH(z); PC += d; break; }
        case 0x20: case 0x28: case 0x30: case 0x38:
            if (cond(z, (op >> 3) & 3)) { int8_t d = (int8_t)FETCH(z); PC += d; cyc += 5; } else PC++;
            break;
        case 0x27: daa(z); break;
        case 0x2f: A = ~A; F = (F & (FS | FZ | FP | FC)) | FH | FN | (A & (FX | FY)); break;
        case 0x37: F = (F & (FS | FZ | FP)) | FC | (A & (FX | FY)); break;
        case 0x3f: F = ((F & (FS | FZ | FP | FC)) | ((F & FC) << 4) | (A & (FX | FY))) ^ FC; break;

        // ---- 0xc0..0xff
        case 0xc0: case 0xc8: case 0xd0: case 0xd8: case 0xe0: case 0xe8: case 0xf0: case 0xf8:
            if (cond(z, (op >> 3) & 7)) { PC = POP(z); cyc += 6; }
            break;
        case 0xc1: BC = POP(z); break;
        case 0xd1: DE = POP(z); break;
        case 0xe1: xr->w = POP(z); break;
        case 0xf1: z->af.w = POP(z); break;
        case 0xc5: PUSH(z, BC); break;
        case 0xd5: PUSH(z, DE); break;
        case 0xe5: PUSH(z, xr->w); break;
        case 0xf5: PUSH(z, z->af.w); break;
        case 0xc2: case 0xca: case 0xd2: case 0xda: case 0xe2: case 0xea: case 0xf2: case 0xfa:
            nn = FETCH16(z); if (cond(z, (op >> 3) & 7)) PC = nn; break;
        case 0xc3: PC = FETCH16(z); break;
        case 0xc4: case 0xcc: case 0xd4: case 0xdc: case 0xe4: case 0xec: case 0xf4: case 0xfc:
            nn = FETCH16(z); if (cond(z, (op >> 3) & 7)) { PUSH(z, PC); PC = nn; cyc += 7; }
            break;
        case 0xcd: nn = FETCH16(z); PUSH(z, PC); PC = nn; break;
        case 0xc6: case 0xce: case 0xd6: case 0xde: case 0xe6: case 0xee: case 0xf6: case 0xfe:
            alu(z, (op >> 3) & 7, FETCH(z)); break;
        case 0xc7: case 0xcf: case 0xd7: case 0xdf: case 0xe7: case 0xef: case 0xf7: case 0xff:
            PUSH(z, PC); PC = op & 0x38; break;
        case 0xc9: PC = POP(z); break;
        case 0xd3: v = FETCH(z); z80_out((A << 8) | v, A); break;
        case 0xdb: v = FETCH(z); A = z80_in((A << 8) | v); break;
        case 0xd9: { uint16_t t;
            t = BC; BC = z->bc2; z->bc2 = t;
            t = DE; DE = z->de2; z->de2 = t;
            t = HL; HL = z->hl2; z->hl2 = t; break; }
        case 0xe3: { uint16_t t = RD16(SP); WR16(SP, xr->w); xr->w = t; break; }
        case 0xe9: PC = xr->w; break;
        case 0xeb: { uint16_t t = DE; DE = HL; HL = t; break; }
        case 0xf3: z->iff1 = z->iff2 = 0; break;
        case 0xfb: z->iff1 = z->iff2 = 1; z->ei_delay = 1; break;
        case 0xf9: SP = xr->w; break;
        case 0xcb: return exec_cb(z, idx) + (idx ? 0 : 0);
        case 0xed: return exec_ed(z);
        case 0xdd: z->r++; return 4 + exec_op(z, FETCH(z), 1) - 0;   // chained prefix
        case 0xfd: z->r++; return 4 + exec_op(z, FETCH(z), 2) - 0;
    }
    return cyc;
}

// ---------------------------------------------------------------- public

void z80_init(void) {
    for (int i = 0; i < 256; i++) {
        uint8_t f = (i & (FS | FX | FY)) | (i ? 0 : FZ);
        SZ[i] = f;
        int p = 0;
        for (int b = 0; b < 8; b++) p ^= (i >> b) & 1;
        SZP[i] = f | (p ? 0 : FP);
    }
}

void z80_reset(z80_t *z) {
    uint8_t il = z->int_line;
    memset(z, 0, sizeof(*z));
    z->int_line = il;
    z->af.w = 0xffff;
    z->sp = 0xffff;
}

int Z80_FN(z80_run)(z80_t *z, int cycles) {
    int done = 0;
    while (done < cycles) {
        // maskable interrupt (level triggered)
        if (z->int_line && z->iff1 && !z->ei_delay) {
            z->halted = 0;
            z->int_ack++;
            z->iff1 = z->iff2 = 0;
            z->r++;
            PUSH(z, PC);
            int c = (z->im == 2) ? 19 : 13;
            if (z->im == 2) PC = RD16((z->i << 8) | 0xff);
            else PC = 0x38;                   // IM0 with 0xFF on the bus = RST 38
            done += c; z->cycles += c;
            continue;
        }
        z->ei_delay = 0;
        if (z->halted) { z->r++; done += 4; z->cycles += 4; continue; }   // HALT: NOPs until interrupt/reset
        uint8_t op = FETCH(z);
        z->r = (z->r & 0x80) | ((z->r + 1) & 0x7f);
        // z->cycles is kept up to date per instruction, so z80_in/z80_out can
        // synchronise the emulated time with real time at the moment of the I/O
        int c = exec_op(z, op, 0);
        done += c; z->cycles += c;
    }
    return done;
}
