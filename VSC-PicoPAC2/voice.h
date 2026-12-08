#pragma once
#include <stdint.h>
// "The Voice" emulation (see voice.c)
#define VOICE_Q_SIZE 64
extern volatile uint8_t voice_on;
extern volatile uint16_t voice_q[VOICE_Q_SIZE];
extern volatile uint32_t voice_q_head, voice_q_tail;
int  voice_load(uint8_t *buf);     // 1 = speech ROMs found
void voice_run(void);              // core0, never returns

// core1: MOVX write seen (P14 low, A7 = 1)
static inline void voice_push(uint8_t addr, uint8_t data) {
	uint32_t h = voice_q_head;
	if (h - voice_q_tail < VOICE_Q_SIZE) {
		voice_q[h & (VOICE_Q_SIZE - 1)] = (uint16_t)(addr << 8 | data);
		voice_q_head = h + 1;
	}
}
