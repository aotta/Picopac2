/*
//  PicoPAC2 - Virtual cassette for the C7420 Home Computer Module
//
//  The C7420 BASIC writes the tape signal on the Z80 port with A6 low:
//    OUT d0 = data, d1 = clock, d7 = motor (motor on if d7 or d0)
//    IN  d7 = data, d6 = clock
//  On tape every byte is: start bit + 8 data bits (LSB first), each bit made of
//  2 "units" of 4 clock half periods (~375 T-states each), followed by a gap of
//  5 silent units. A recording starts with a leader of 32768 half periods.
//
//  This module decodes the signal into plain bytes while recording (CSAVE) and
//  regenerates the exact signal from the bytes while playing (CLOAD), so a tape
//  file only holds the bytes as they are on tape (sync, header, program).
//  Timing is in Z80 T-states, so it does not depend on the emulation speed.
*/
#ifndef __C7420_TAPE_H__
#define __C7420_TAPE_H__

#include <stdint.h>
#include <stdbool.h>

#define TAPE_MAX 32768                 // max bytes of one recording
#define TAPE_NAME_LEN 6                // the C7420 BASIC keeps 6 characters of a tape name

typedef enum { TAPE_IDLE, TAPE_RECORD, TAPE_PLAY_REQUEST, TAPE_PLAY } tape_state_t;

// Shared buffer (provided by the host, TAPE_MAX bytes)
extern uint8_t *tape_buf;

// Called by the Z80 port handlers (port with A6 low)
void    tape_out(uint8_t value, uint32_t cycles);
uint8_t tape_in(uint32_t cycles);

// State for the host
tape_state_t tape_state(void);
bool     tape_motor(void);
// Recording finished (motor off): returns the number of bytes in tape_buf (0 = nothing), clears the flag
uint32_t tape_take_recording(void);
// Name stored in a recording header (A-Z, 0-9, '-', '_'), "" if none
void     tape_recording_name(char *out, int max);
// Same, keeping upper/lower case as typed in BASIC (used for the file name)
void     tape_recording_name_case(char *out, int max);
// Start playing len bytes of tape_buf (the host loaded them); gap_cycles of silence first
void     tape_play(uint32_t len, uint32_t gap_cycles);
// True when the current playback reached its end (host may queue the next file)
bool     tape_play_done(void);
// Stop everything (e.g. Z80 reset)
void     tape_reset(void);

// Helper: sanitise a name typed in BASIC into a file name (same rules as above)
void     tape_clean_name(const uint8_t *src, int maxlen, char *out, int max);

// ---- Text listings (O2EM compatible .bas) --------------------------------------
// A text file starts with a line like  ' address: 0x88C1 init: 00010 name: heli
// followed by the program lines ("00010 REM ...").
//
// Text -> tape image in tape_buf: call tape_text_begin(), then tape_text_line()
// for every line of the file, then tape_text_end() which returns the size of the
// tape image (0 = error / empty program).
void     tape_text_begin(const char *default_name);
void     tape_text_line(const char *line);
uint32_t tape_text_end(void);
// Tape image (as recorded by CSAVE) -> text: emit() is called for each output
// line (without line terminator). Returns false if the image has no valid program.
bool     tape_to_text(const uint8_t *img, uint32_t len, void (*emit)(const char *line, void *ctx), void *ctx);

#endif
