/*
//  PicoPAC2 - Compact Z80 interpreter for the C7010 / C7420 module emulation
//
//  Memory is accessed through 1 KB page tables (z80_rmap / z80_wmap) so the
//  hot path needs no callbacks. I/O goes through z80_in() / z80_out(), which
//  the host must provide.
*/
#ifndef __Z80_H__
#define __Z80_H__

#include <stdint.h>

typedef union {
    uint16_t w;
    struct { uint8_t l, h; } b;   // little endian (ARM / x86)
} z80_pair;

typedef struct {
    z80_pair af, bc, de, hl, ix, iy;
    uint16_t sp, pc;
    uint16_t af2, bc2, de2, hl2;
    uint8_t  i, r, iff1, iff2, im, halted, ei_delay;
    volatile uint8_t int_line;    // 1 = /INT asserted (level), set by the host
    uint8_t  int_ack;             // incremented every time an interrupt is accepted
    uint32_t cycles;              // T-states executed (updated after every instruction)
} z80_t;

// 64 pages of 1 KB. Every read page must point to valid memory
// (use a page filled with 0xFF for unmapped space).
// A NULL write page means "ROM / not writable".
extern uint8_t *z80_rmap[64];
extern uint8_t *z80_wmap[64];

// Provided by the host
uint8_t z80_in(uint16_t port);
void    z80_out(uint16_t port, uint8_t value);

void z80_init(void);                       // builds flag tables, call once
void z80_reset(z80_t *z);
int  z80_run(z80_t *z, int cycles);        // runs at least 'cycles' T-states, returns T-states used

#endif
