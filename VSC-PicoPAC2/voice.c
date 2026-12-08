// "The Voice" (Magnavox/Philips speech module) emulation for the PicoPAC.
//
// SP0256 core: C port of the MAME sp0256 device.
//   license:BSD-3-Clause
//   copyright-holders:Joseph Zbiciak,Tim Lindner
//   (GI SP0256 Narrator Speech Processor, by Joe Zbiciak, ported to MAME by
//   tim lindner). See the BSD-3-Clause notice at the end of this file.
// The Voice wiring follows MAME's o2_voice device (Wilbert Pol, Fabio Priuli,
// BSD-3-Clause): MOVX write with P14 low and A7=1 -> A0-A6 = SP0256 address,
// D5=0 resets the SP0256; T0 = !LRQ. SP0256 clock 3.12 MHz -> 10 kHz samples.
//
// Speech ROM map (64 KB SP0256 space, as MAME):
//   1000h-17FFh sp0256b-019.bin   (internal ROM of the SP0256B-019)
//   4000h-7FFFh spr128-003.bin    (speech ROM inside The Voice)
//   8000h-BFFFh spr128-004.bin    (speech ROM in the Sid the Spellbinder cartridge)
// The files are read from /voice or /O2Voice on the PicoPAC flash drive.

#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <stdbool.h>
#include "pico/stdlib.h"
#include "hardware/gpio.h"
#include "hardware/pwm.h"
#include "ff.h"
#include "voice.h"

#define VOICE_PWM_PIN  28         // GP28 (J3 pin 9 on the PicoPAC board)
#define VOICE_PWM_PIN2 29         // GP29 (J3 pin 8): same signal inverted. A piezo between
                                  // GP28 and GP29 gets twice the swing (bridge, +6 dB)
#define VOICE_GAIN_SHIFT 3        // sample >> 3 -> PWM: smaller = louder (2 = +6 dB, clips more)
#define VOICE_T0_PIN   27         // T0 on the cartridge connector
#define VOICE_PWM_TOP  1023       // 270 MHz / 1024 = 264 kHz carrier
#define SAMPLE_US      100        // 10 kHz

volatile uint8_t voice_on = 0;                 // set before the game starts
volatile uint16_t voice_q[VOICE_Q_SIZE];       // core1 -> core0: addr<<8 | data
volatile uint32_t voice_q_head = 0, voice_q_tail = 0;

static uint8_t *vrom;                          // 0xC000 bytes, see voice_load()
#define VROM_SIZE 0xC000

/* ======================================================================== */
/*  SP0256                                                                  */
/* ======================================================================== */
#define PER_PAUSE    (64)
#define PER_NOISE    (64)
#define FIFO_ADDR    (0x1800 << 3)

typedef struct {
	int       rpt, cnt;
	uint32_t  per, rng;
	int       amp;
	int16_t   f_coef[6];
	int16_t   b_coef[6];
	int16_t   z_data[6][2];
	uint8_t   r[16];
	int       interp;
} lpc12_t;

static lpc12_t  filt;
static int      sp_silent, sp_lrq, sp_ald, sp_pc, sp_stack, sp_halted;
static uint32_t sp_mode, sp_page;

static inline int16_t limit(int16_t s) {
	if (s >  8191) return  8191;
	if (s < -8192) return -8192;
	return s;
}

// one filter step; returns 1 if a sample was produced (MAME lpc12_t::update, num_samp = 1)
static int lpc12_update1(int16_t *out) {
	bool do_int = false;
	uint16_t samp = 0;
	if (filt.per) {
		if (filt.cnt <= 0) {
			filt.cnt += filt.per;
			samp = filt.amp;
			filt.rpt--;
			do_int = filt.interp;
			for (int j = 0; j < 6; j++) filt.z_data[j][1] = filt.z_data[j][0] = 0;
		} else {
			samp = 0;
			filt.cnt--;
		}
	} else {
		if (--filt.cnt <= 0) {
			do_int = filt.interp;
			filt.cnt = PER_NOISE;
			filt.rpt--;
			for (int j = 0; j < 6; j++) filt.z_data[j][0] = filt.z_data[j][1] = 0;
		}
		const bool bit = filt.rng & 1;
		filt.rng = (filt.rng >> 1) ^ (bit ? 0x4001 : 0);
		samp = bit ? filt.amp : -filt.amp;
	}
	if (do_int) {
		filt.r[0] += filt.r[14];
		filt.r[1] += filt.r[15];
		filt.amp = (filt.r[0] & 0x1F) << ((filt.r[0] & 0xE0) >> 5);
		filt.per = filt.r[1];
	}
	if (filt.rpt <= 0) return 0;
	for (int j = 0; j < 6; j++) {
		samp += ((int)filt.b_coef[j] * (int)filt.z_data[j][1]) >> 9;
		samp += ((int)filt.f_coef[j] * (int)filt.z_data[j][0]) >> 8;
		filt.z_data[j][1] = filt.z_data[j][0];
		filt.z_data[j][0] = samp;
	}
	*out = limit((int16_t)samp) << 2;
	return 1;
}

static const int16_t qtbl[128] = {
	0,      9,      17,     25,     33,     41,     49,     57,
	65,     73,     81,     89,     97,     105,    113,    121,
	129,    137,    145,    153,    161,    169,    177,    185,
	193,    201,    209,    217,    225,    233,    241,    249,
	257,    265,    273,    281,    289,    297,    301,    305,
	309,    313,    317,    321,    325,    329,    333,    337,
	341,    345,    349,    353,    357,    361,    365,    369,
	373,    377,    381,    385,    389,    393,    397,    401,
	405,    409,    413,    417,    421,    425,    427,    429,
	431,    433,    435,    437,    439,    441,    443,    445,
	447,    449,    451,    453,    455,    457,    459,    461,
	463,    465,    467,    469,    471,    473,    475,    477,
	479,    481,    482,    483,    484,    485,    486,    487,
	488,    489,    490,    491,    492,    493,    494,    495,
	496,    497,    498,    499,    500,    501,    502,    503,
	504,    505,    506,    507,    508,    509,    510,    511
};

static inline int16_t IQ(uint8_t x) { return (x & 0x80) ? qtbl[0x7F & -x] : -qtbl[x]; }

static void lpc12_regdec(void) {
	filt.amp = (filt.r[0] & 0x1F) << ((filt.r[0] & 0xE0) >> 5);
	filt.cnt = 0;
	filt.per = filt.r[1];
	for (int i = 0; i < 6; i++) {
		filt.b_coef[i] = IQ(filt.r[2 + 2 * i]);
		filt.f_coef[i] = IQ(filt.r[3 + 2 * i]);
	}
	filt.interp = filt.r[14] || filt.r[15];
}

#include "sp0256_tables.inc"

static inline uint32_t bitrev32(uint32_t val) {
	val = ((val & 0xFFFF0000) >> 16) | ((val & 0x0000FFFF) << 16);
	val = ((val & 0xFF00FF00) >>  8) | ((val & 0x00FF00FF) <<  8);
	val = ((val & 0xF0F0F0F0) >>  4) | ((val & 0x0F0F0F0F) <<  4);
	val = ((val & 0xCCCCCCCC) >>  2) | ((val & 0x33333333) <<  2);
	val = ((val & 0xAAAAAAAA) >>  1) | ((val & 0x55555555) <<  1);
	return val;
}

static inline uint32_t rd(uint32_t a) { a &= 0xffff; return a < VROM_SIZE ? vrom[a] : 0; }

static uint32_t getb(int len) {
	// The Voice has no SPB640 FIFO: the PC always fetches from ROM
	uint32_t d0 = rd(sp_pc >> 3), d1 = rd((sp_pc + 8) >> 3);
	uint32_t data = ((d1 << 8) | d0) >> (sp_pc & 7);
	sp_pc += len;
	return data & ((1 << len) - 1);
}

static void sp_reset(void) {
	memset(&filt, 0, sizeof(filt));
	sp_halted = 1;
	filt.rpt  = -1;
	filt.rng  = 1;
	sp_lrq    = 1;
	sp_ald    = 0;
	sp_pc     = 0;
	sp_stack  = 0;
	sp_mode   = 0;
	sp_page   = 0x1000 << 3;
	sp_silent = 1;
}

static void sp_ald_w(uint8_t data) {
	if (!sp_lrq) return;                 // busy: dropped, as on the chip
	sp_lrq = 0;
	sp_ald = data << 4;
}

static void micro(void) {
	while (filt.rpt <= 0) {
		if (sp_halted && !sp_lrq) {
			sp_pc     = sp_ald | (0x1000 << 3);
			sp_halted = 0;
			sp_lrq    = 1;
			sp_ald    = 0;
			memset(filt.r, 0, 16);
		}
		if (sp_halted) {
			filt.rpt = 1;
			sp_lrq   = 1;
			sp_ald   = 0;
			memset(filt.r, 0, 16);
			return;
		}

		uint8_t immed4 = getb(4);
		uint8_t opcode = getb(4);
		int repeat = 0, ctrl_xfer = 0;

		switch (opcode) {
		case 0x0:
			if (immed4) {
				sp_page = bitrev32(immed4) >> 13;
			} else {
				uint32_t btrg = sp_stack;
				sp_stack = 0;
				if (!btrg) { sp_halted = 1; sp_pc = 0; ctrl_xfer = 1; }
				else       { sp_pc = btrg; ctrl_xfer = 1; }
			}
			break;
		case 0xE:
		case 0xD: {
			uint32_t btrg = sp_page | (bitrev32(immed4) >> 17) | (bitrev32(getb(8)) >> 21);
			ctrl_xfer = 1;
			if (opcode == 0xD) sp_stack = (sp_pc + 7) & ~7;
			sp_pc = btrg;
			break;
		}
		case 0x1:
			sp_mode = ((immed4 & 8) >> 2) | (immed4 & 4) | ((immed4 & 3) << 4);
			break;
		default:
			repeat = immed4 | (sp_mode & 0x30);
			break;
		}
		if (opcode != 1) sp_mode &= 0xF;

		if (ctrl_xfer) continue;             // no FIFO on The Voice
		if (!repeat) continue;

		filt.rpt = repeat + 1;

		int i = (opcode << 3) | (sp_mode & 6);
		int idx0 = sp0256_df_idx[i++];
		int idx1 = sp0256_df_idx[i];
		if (idx0 < 0 || idx1 < idx0) { sp_halted = 1; continue; }

		for (i = idx0; i <= idx1; i++) {
			uint16_t cr = sp0256_datafmt[i];
			int len = CR_LEN(cr), shf = CR_SHF(cr), prm = CR_PRM(cr);
			int clra = cr & CR_CLRA, clr5 = cr & CR_CLR5;
			int delta = cr & CR_DELTA, field = cr & CR_FIELD;
			int8_t value = 0;

			if (clra) { memset(filt.r, 0, 16); sp_silent = 1; }
			if (clr5) filt.r[B5] = filt.r[F5] = 0;
			if (!len) continue;
			value = getb(len);
			if (delta && (value & (1 << (len - 1)))) value |= -1 << len;
			if (shf) value <<= shf;
			sp_silent = 0;
			if (field) {
				filt.r[prm] &= ~(~0 << shf);
				filt.r[prm] |= value;
				continue;
			}
			if (delta) { filt.r[prm] += value; continue; }
			filt.r[prm] = value;
		}
		if (opcode == 0xF) { sp_silent = 1; filt.r[1] = PER_PAUSE; }
		lpc12_regdec();
		break;
	}
}

// next 10 kHz sample (MAME sound_stream_update with one sample)
static int16_t sp_sample(void) {
	for (int guard = 0; guard < 256; guard++) {
		if (filt.rpt <= 0) micro();
		if (sp_silent && filt.rpt <= 0) return 0;
		int16_t s;
		if (lpc12_update1(&s)) return s;
	}
	return 0;
}

/* ======================================================================== */
/*  PicoPAC side                                                            */
/* ======================================================================== */
static int load_part(const char *dir, const char *name, uint32_t at, uint32_t size) {
	char path[48];
	FIL f;
	UINT br = 0;
	snprintf(path, sizeof(path), "%s/%s", dir, name);
	if (f_open(&f, path, FA_READ) != FR_OK) return 0;
	f_read(&f, &vrom[at], size, &br);
	f_close(&f);
	return br == size;
}

// buf: at least 0xC000 bytes of RAM free while the game runs. Returns 1 if the
// speech ROMs were found (019 + 003 are required, 004 is optional).
int voice_load(uint8_t *buf) {
	static const char *dirs[] = { "/voice", "/O2Voice", "/o2voice" };
	FATFS fs;
	int ok = 0;
	vrom = buf;
	memset(vrom, 0, VROM_SIZE);
	if (f_mount(&fs, "", 1) != FR_OK) return 0;
	for (int d = 0; d < 3 && !ok; d++) {
		if (load_part(dirs[d], "sp0256b-019.bin", 0x1000, 0x0800) &&
		    load_part(dirs[d], "spr128-003.bin",  0x4000, 0x4000)) {
			load_part(dirs[d], "spr128-004.bin", 0x8000, 0x4000);
			ok = 1;
		}
	}
	f_mount(0, "", 1);
	return ok;
}

// core0, never returns: SP0256 + PWM audio + T0
void __not_in_flash_func(voice_run)(void) {
	sp_reset();

	gpio_set_function(VOICE_PWM_PIN, GPIO_FUNC_PWM);
	uint slice = pwm_gpio_to_slice_num(VOICE_PWM_PIN);
	pwm_config cfg = pwm_get_default_config();
	pwm_config_set_clkdiv(&cfg, 1.0f);
	pwm_config_set_wrap(&cfg, VOICE_PWM_TOP);
	pwm_init(slice, &cfg, true);
	gpio_set_function(VOICE_PWM_PIN2, GPIO_FUNC_PWM);   // GP28/GP29 = channels A/B of one slice
	pwm_set_output_polarity(slice, false, true);         // B inverted -> bridge output
	pwm_set_both_levels(slice, (VOICE_PWM_TOP + 1) / 2, (VOICE_PWM_TOP + 1) / 2);

	gpio_init(VOICE_T0_PIN);
	gpio_set_dir(VOICE_T0_PIN, GPIO_OUT);
	gpio_put(VOICE_T0_PIN, 0);                // LRQ high = ready -> T0 low

	bool was_reset = false;
	uint32_t t = time_us_32();
	while (1) {
		// commands from the console (core1 queue)
		while (voice_q_tail != voice_q_head) {
			uint16_t e = voice_q[voice_q_tail & (VOICE_Q_SIZE - 1)];
			voice_q_tail++;
			uint8_t addr = e >> 8, data = e & 0xff;
			bool reset = !(data & 0x20);       // D5: 7474 to SP0256B reset
			if (reset) sp_reset();
			else if (!was_reset) sp_ald_w(addr & 0x7f);
			was_reset = reset;
		}
		gpio_put(VOICE_T0_PIN, sp_lrq ? 0 : 1);

		if ((int32_t)(time_us_32() - t) >= SAMPLE_US) {
			t += SAMPLE_US;
			int16_t s = sp_sample();
			int lvl = s >> VOICE_GAIN_SHIFT;   // typical speech peaks ~ +/-8000
			if (lvl > 511) lvl = 511;
			if (lvl < -511) lvl = -511;
			lvl += (VOICE_PWM_TOP + 1) / 2;
			pwm_set_both_levels(slice, lvl, lvl);
			gpio_put(VOICE_T0_PIN, sp_lrq ? 0 : 1);
		}
	}
}

/*
 * BSD-3-Clause license of the MAME sp0256 / o2_voice code this file is based on:
 *
 * Redistribution and use in source and binary forms, with or without modification,
 * are permitted provided that the following conditions are met:
 * 1. Redistributions of source code must retain the above copyright notice, this
 *    list of conditions and the following disclaimer.
 * 2. Redistributions in binary form must reproduce the above copyright notice, this
 *    list of conditions and the following disclaimer in the documentation and/or
 *    other materials provided with the distribution.
 * 3. Neither the name of the copyright holder nor the names of its contributors may
 *    be used to endorse or promote products derived from this software without
 *    specific prior written permission.
 *
 * THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDERS AND CONTRIBUTORS "AS IS" AND
 * ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE IMPLIED
 * WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR PURPOSE ARE DISCLAIMED.
 * IN NO EVENT SHALL THE COPYRIGHT HOLDER OR CONTRIBUTORS BE LIABLE FOR ANY DIRECT,
 * INDIRECT, INCIDENTAL, SPECIAL, EXEMPLARY, OR CONSEQUENTIAL DAMAGES (INCLUDING, BUT
 * NOT LIMITED TO, PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES; LOSS OF USE, DATA, OR
 * PROFITS; OR BUSINESS INTERRUPTION) HOWEVER CAUSED AND ON ANY THEORY OF LIABILITY,
 * WHETHER IN CONTRACT, STRICT LIABILITY, OR TORT (INCLUDING NEGLIGENCE OR OTHERWISE)
 * ARISING IN ANY WAY OUT OF THE USE OF THIS SOFTWARE, EVEN IF ADVISED OF THE
 * POSSIBILITY OF SUCH DAMAGE.
 */
