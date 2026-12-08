/*
//                       PicoPAC MultiCART by Andrea Ottaviani 2024
//
//  VIDEOPAC  multicart based on Raspberry Pico board -
//
//  More info on https://github.com/aotta/ 
//
//   parts of code are directly from the A8PicoCart project by Robin Edwards 2023
//  
//   Needs to be a release NOT debug build for the cartridge emulation to work
// 
//   Edit myboard.h depending on the type of flash memory on the pico clone//
//
//   v. 1.0 2024-08-05 : Initial version for Pi Pico 
//   v. 2.0 2026-11    : C7010 Chess and C7420 Home Computer (BASIC) module emulation (PicoPAC2)
//
*/


#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "pico/multicore.h"
#include "hardware/gpio.h"
#include "pico/platform.h"
#include "pico/stdlib.h"
#include "hardware/vreg.h"
#include "pico/divider.h"
#include "hardware/flash.h"
#include "hardware/sync.h"
#include "hardware/timer.h"


#include "tusb.h"
#include "ff.h"
#include "fatfs_disk.h"
#include "z80.h"
#include "c7420_tape.h"
#include "menu_rom.h"
#include "voice.h"       // The Voice (SP0256) emulation

// Test build: 1 = skip the menu and start the game in autostart_rom.h at power-on
// (make it with: python make_autostart.py game.bin). 0 = normal PicoPAC menu.
#define AUTOSTART_GAME 0
#if AUTOSTART_GAME
#include "autostart_rom.h"
#endif     // PicoPAC 2 menu (selectgame2/pp2menu.bin)

// Pico pin usage definitions

#define A0_PIN    0
#define A1_PIN    1
#define A2_PIN    2
#define A3_PIN    3
#define A4_PIN    4
#define A5_PIN    5
#define A6_PIN    6
#define A7_PIN    7
#define A8_PIN    8
#define A9_PIN    9
#define A10_PIN  10
#define A11_PIN  11
#define P11_PIN  12
#define P10_PIN  13
#define D0_PIN   14
#define D1_PIN   15
#define D2_PIN   16
#define D3_PIN   17
#define D4_PIN   18
#define D5_PIN   19
#define D6_PIN   20
#define D7_PIN   21
#define PSEN_PIN 22
#define WR_PIN 23
#define CS_PIN 24   // P14
#define LED_PIN  25 
#define NOTCS_PIN  26 
#define TD_PIN  27 

// Pico pin usage masks
#define A0_PIN_MASK     0x00000001L //gpio 0
#define A1_PIN_MASK     0x00000002L
#define A2_PIN_MASK     0x00000004L
#define A3_PIN_MASK     0x00000008L
#define A4_PIN_MASK     0x00000010L
#define A5_PIN_MASK     0x00000020L
#define A6_PIN_MASK     0x00000040L
#define A7_PIN_MASK     0x00000080L
#define A8_PIN_MASK     0x00000100L
#define A9_PIN_MASK     0x00000200L
#define A10_PIN_MASK    0x00000400L
#define A11_PIN_MASK    0x00000800L
#define P11_PIN_MASK    0x00001000L  // P11 high bank select
#define P10_PIN_MASK    0x00002000L  // P10 low bank select
#define D0_PIN_MASK     0x00004000L //gpio 14
#define D1_PIN_MASK     0x00008000L
#define D2_PIN_MASK     0x00010000L
#define D3_PIN_MASK     0x00020000L
#define D4_PIN_MASK     0x00040000L
#define D5_PIN_MASK     0x00080000L  // gpio 19
#define D6_PIN_MASK     0x00100000L
#define D7_PIN_MASK     0x00200000L
#define PSEN_PIN_MASK   0x00400000L //gpio 22
#define WR_PIN_MASK     0x00800000L //gpio 23  
#define CS_PIN_MASK     0x01000000L //gpio 24   - P14  
#define LED_PIN_MASK    0x02000000L //gpio 25   
#define NOTCS_PIN_MASK  0x04000000L //gpio 26  
#define TD_PIN_MASK     0x08000000L //gpio 27 

// Aggregate Pico pin usage masks
#define ALL_GPIO_MASK  	0x0FFFFFFFL
#define BUS_PIN_MASK    0x00003FFFL
#define BANK_PIN_MASK   0x00003000L
#define DATA_PIN_MASK   0x003FC000L
#define FLAG_MASK       0x0FC00000L
#define ALWAYS_IN_MASK  (BUS_PIN_MASK | FLAG_MASK)
#define ALWAYS_OUT_MASK (DATA_PIN_MASK )

#define SET_DATA_MODE_OUT   gpio_set_dir_out_masked(DATA_PIN_MASK)
#define SET_DATA_MODE_IN    gpio_set_dir_in_masked(DATA_PIN_MASK)
#define SET_LED_ON    	gpio_init(PICO_DEFAULT_LED_PIN);(PICO_DEFAULT_LED_PIN,GPIO_OUT);gpio_put(PICO_DEFAULT_LED_PIN,true);
#define SET_LED_OFF    	gpio_init(PICO_DEFAULT_LED_PIN);gpio_set_dir(PICO_DEFAULT_LED_PIN,GPIO_OUT);gpio_put(PICO_DEFAULT_LED_PIN,false);

// We're going to erase and reprogram a region 256k from the start of flash.
// Once done, we can access this at XIP_BASE + 256k.


char RBLo,RBHi;
#define BINLENGTH  1024*128+1
unsigned char rom_table[8][4096];
unsigned char new_rom_table[8][4096];
unsigned char extROM[1024];
unsigned char RAM[1024];
unsigned char files[256*255] = {0};
unsigned char nomefiles[32*25] = {0};
char curPath[256] = "";
char path[256];
volatile char cmd=0;
char errorBuf[40];
bool cmd_executing;
volatile int bankswitch;
int bksw=0;
int romsize;
int lastpos;
volatile u_int8_t bank_type=1;
volatile u_int8_t new_bank_type=1;
volatile char gamechoosen=0;
// game start without the RESET key: the menu parks the CPU in "bootloop: jmp bootloop"
// at 07ECh; when boot_req is set core1 serves that jump as "jmp 0000h" (BIOS reset)
#define MENU_BOOTLOOP 0x07ec
// boot_req: core1 plays the loop itself (the ROM can be swapped meanwhile),
// boot_go: the next pass through the loop becomes JMP 000h
volatile uint8_t boot_req = 0;
volatile uint8_t boot_parked = 0;
volatile uint8_t boot_go = 0;
volatile uint8_t boot_jumped = 0;
volatile char newgame=0;

// C7010 / C7420 module state, shared between core1 (bus) and core0 (Z80)
volatile uint8_t mod_latch0 = 0xff;   // Z80 -> Videopac
volatile uint8_t mod_pend0 = 0;       // latch0 written by the Z80, not yet read by the Videopac
volatile uint8_t mod_latch1 = 0xff;   // Videopac -> Z80
volatile uint8_t mod_reset = 1;       // Z80 /RESET asserted
volatile uint8_t mod_int = 0;         // Z80 /INT asserted (C7420 only)
volatile uint8_t mod_reset_req = 0;   // reset pulse seen (the Videopac pulses it for ~10 us only)
volatile uint8_t mod_int_req = 0;     // INT pulse seen (~12 us), kept until the Z80 accepts it
volatile uint8_t diag_step = 0;       // diagnostic: how far the Videopac <-> Z80 handshake got (LED)

// Diagnostic steps (the LED blinks diag_step times, then pauses)
//  C7420 basic: 1 reset  2 Z80 OUT  3 VP read latch0  4 Z80 took INT  5 Z80 OUT  6 VP read  7 VP wrote latch1
//  C7010 chess: 1 reset  2 VP wrote latch1 (keys)  3 VP read latch0  4 Z80 sent a command (move entered)
//               5 VP read it  6 VP wrote the 01 acknowledge  7 Z80 received the acknowledge
//               8 Z80 received F3 (from square ack)  9 F4 (to square ack)  10 F7 (end ack)
//               11 Z80 started sending the computer's move
static inline void diag_adv(uint8_t k) { if (diag_step == k - 1) diag_step = k; }

// ---- Bus logger (C7010 debug) -------------------------------------------------
// Set C7010_BUSLOG to 1 to record the Videopac bus during a move into /buslog.txt
// (debug only: it adds work to the core1 bus loop)
#define C7010_BUSLOG 0

// core1 records every MOVX cycle of the Videopac (read or write, any address)
// into a circular buffer; core0 records the Z80 port accesses. When the Z80
// sends its first command (a move was entered) the log runs for LOG_AFTER more
// bus events, then core0 writes everything to /buslog.txt on the flash disk.
#define LOG_SIZE   2048                   // power of two
#define LOG_MASK   (LOG_SIZE - 1)
#define LOG_AFTER  1500
#define ZLOG_SIZE  256
// in the 'files' buffer, above the Z80 RAM (files is free once a game has been chosen;
// core1 may start logging before core0 reaches module_run, so the pointers are constant)
static uint32_t *const log_ev = (uint32_t *)&files[0x6000];
static uint32_t *const log_t  = (uint32_t *)&files[0x8000];
static volatile uint32_t log_n = 0;
static volatile uint32_t log_stop_at = 0;
static volatile uint8_t  log_state = 0;   // 0 = running, 1 = triggered, 2 = frozen, 3 = written
static uint32_t zlog_ev[ZLOG_SIZE], zlog_t[ZLOG_SIZE];
static volatile uint32_t zlog_n = 0;

// entry: bit31 = write, bit30 = driven by PicoPAC, bit18 P14, bit17 P11, bit16 P10, 15..8 data, 7..0 address
static inline void __not_in_flash_func(log_put)(uint32_t e) {
	if (log_state >= 2) return;
	uint32_t n = log_n;
	log_ev[n & LOG_MASK] = e;
	log_t[n & LOG_MASK] = timer_hw->timerawl;
	log_n = n + 1;
	if (log_state == 1 && n + 1 >= log_stop_at) log_state = 2;
}
static inline uint32_t __not_in_flash_func(log_entry)(uint32_t pins, uint8_t data, bool write, bool driven) {
	return (write ? 0x80000000u : 0) | (driven ? 0x40000000u : 0) |
	       ((pins & CS_PIN_MASK) ? (1u << 18) : 0) | ((pins & P11_PIN_MASK) ? (1u << 17) : 0) |
	       ((pins & P10_PIN_MASK) ? (1u << 16) : 0) | ((uint32_t)data << 8) | (pins & 0xff);
}
static inline void __not_in_flash_func(zlog_put)(uint32_t e) {   // core0 only, circular
	uint32_t n = zlog_n;
	if (log_state >= 2) return;
	zlog_ev[n & (ZLOG_SIZE - 1)] = e;
	zlog_t[n & (ZLOG_SIZE - 1)] = timer_hw->timerawl;
	zlog_n = n + 1;
}
char extram[0x100];


////////////////////////////////////////////////////////////////////////////////////
//                     Error(N)
////////////////////////////////////////////////////////////////////////////////////
void error(int numblink){
 	multicore_lockout_start_blocking();	
    sleep_ms(1000);
	gpio_init(PICO_DEFAULT_LED_PIN);
	gpio_set_dir(PICO_DEFAULT_LED_PIN,GPIO_OUT);
  while(1){

    for(int i=0;i<numblink;i++) {
      gpio_put(PICO_DEFAULT_LED_PIN,true);
      sleep_ms(600);
      gpio_put(PICO_DEFAULT_LED_PIN,false);
      sleep_ms(500);
    }
  sleep_ms(2000);
  }
}

/*
 Theory of Operation
 -------------------
 //
 //
 //
*/
#pragma GCC push_options
#pragma GCC optimize ("O3")

void __not_in_flash_func(core1_main()) {
    uint32_t addr;
    char dataWrite=0;
    uint32_t pins;
    u_int8_t bank=0;
	u_int8_t romlatch=0;

	multicore_lockout_victim_init();	
   
    //gpio_set_dir_in_masked(ALWAYS_IN_MASK);
	
   newgame=0;
   gamechoosen=0;

    // Initial conditions
    //SET_DATA_MODE_IN;
	
	u_int8_t boot_armed = 0;
	while(newgame==0) {
	//while(1) {
		 	pins=gpio_get_all();
	        addr = (pins & 0b0111111111111);  
			bank=3-((gpio_get(P10_PIN)+(gpio_get(P11_PIN)*2)));
	   		if (gpio_get(PSEN_PIN)==0) {
				SET_DATA_MODE_OUT;
				if (!boot_req) {                // normal path: as fast as before
    				gpio_put_masked(DATA_PIN_MASK,(rom_table[bank][addr])<<D0_PIN);
				} else {                        // game start: play the menu's bootloop
					u_int8_t d = rom_table[bank][addr];
					if (bank == 0 && addr == MENU_BOOTLOOP) {
						boot_armed = 0;
						if (boot_go) { d = 0x04; boot_armed = 1; }  // JMP 0xx
						else { d = 0xe4; boot_parked = 1; }         // JMP 7xx
					} else if (bank == 0 && addr == MENU_BOOTLOOP + 1) {
						if (boot_armed) { d = 0x00; boot_jumped = 1; }  // -> JMP 000h
						else d = MENU_BOOTLOOP & 0xff;                  // -> JMP 7ECh
					}
    				gpio_put_masked(DATA_PIN_MASK,d<<D0_PIN);
				}
			} 
		  	if((gpio_get(CS_PIN)==0) && (gpio_get(WR_PIN)==0)) {
				   extram[addr & 0xff]=((pins & DATA_PIN_MASK)>>D0_PIN);	
				   if (extram[0xff]==0xaa) {
			         gamechoosen=extram[0xfe];
				   }
			} 
			
		 SET_DATA_MODE_IN;
		}

	SET_DATA_MODE_IN;
	    
	switch (new_bank_type) {
	  case 0:  // standard 2k / 4k
		if (voice_on) {             // same loop + The Voice commands (MOVX, P14 low, A7=1)
			uint32_t vpins = 0;
			bool vlow = false;
			while (1) {
				pins = gpio_get_all();
				addr = (pins & 0b0111111111111);
				bank = gpio_get(P10_PIN) ? 0 : 1;
				if (gpio_get(PSEN_PIN) == 0) {
					SET_DATA_MODE_OUT;
					gpio_put_masked(DATA_PIN_MASK, (rom_table[bank][addr]) << D0_PIN);
				}
				if (!(pins & (1u << CS_PIN)) && !(pins & (1u << WR_PIN))) {
					vpins = pins;           // keep the last sample: data is stable at the end of /WR
					vlow = true;
				} else if (vlow) {
					vlow = false;
					if (vpins & 0x80) voice_push(vpins & 0xff, (vpins & DATA_PIN_MASK) >> D0_PIN);
				}
				SET_DATA_MODE_IN;
			}
		}
        while(1) {	
	    	pins=gpio_get_all();
	        addr = (pins & 0b0111111111111);  
			if (gpio_get(P10_PIN)) {
				bank=0;
			} else {
				bank=1;
			}
			if (gpio_get(PSEN_PIN)==0) {
				SET_DATA_MODE_OUT;
    			gpio_put_masked(DATA_PIN_MASK,(rom_table[bank][addr])<<D0_PIN);
			} 
		 SET_DATA_MODE_IN;
		}
		break;
	  case 1:  // standard 8k
		if (voice_on) {             // same loop + The Voice commands
			uint32_t vpins = 0;
			bool vlow = false;
			while (1) {
				pins = gpio_get_all();
				addr = (pins & 0b0111111111111);
				bank = 3 - ((gpio_get(P10_PIN) + (gpio_get(P11_PIN) * 2)));
				if (gpio_get(PSEN_PIN) == 0) {
					SET_DATA_MODE_OUT;
					gpio_put_masked(DATA_PIN_MASK, (rom_table[bank][addr]) << D0_PIN);
				}
				if (!(pins & (1u << CS_PIN)) && !(pins & (1u << WR_PIN))) {
					vpins = pins;
					vlow = true;
				} else if (vlow) {
					vlow = false;
					if (vpins & 0x80) voice_push(vpins & 0xff, (vpins & DATA_PIN_MASK) >> D0_PIN);
				}
				SET_DATA_MODE_IN;
			}
		}
        while(1) {	
	     	pins=gpio_get_all();
	        addr = (pins & 0b0111111111111);  
			bank=3-((gpio_get(P10_PIN)+(gpio_get(P11_PIN)*2)));
	   	  	
			if (gpio_get(PSEN_PIN)==0) {
				SET_DATA_MODE_OUT;
    			gpio_put_masked(DATA_PIN_MASK,(rom_table[bank][addr])<<D0_PIN); 
		  }
		 SET_DATA_MODE_IN;
		}
		break;
	  case 2:   // XROM
        while(1) {	
			pins=gpio_get_all();
	        addr = (pins & 0b0111111111111); // for all cart but xrom
	  		if ((gpio_get(P11_PIN)==1 && gpio_get(NOTCS_PIN)==1)) {
					SET_DATA_MODE_OUT;
    				gpio_put_masked(DATA_PIN_MASK,(extROM[addr&0x3ff])<<D0_PIN);
			} else {
				if (gpio_get(PSEN_PIN)==0) {
					SET_DATA_MODE_OUT;
    				gpio_put_masked(DATA_PIN_MASK,(rom_table[0][addr])<<D0_PIN);	
				} 
			} 	
			
		 SET_DATA_MODE_IN;
		}
		break;
	  case 3:   // 12k/16k
        while(1) {	
	    	pins=gpio_get_all();
	        addr = (pins & 0b0111111111111); // for all cart but xrom
			if((gpio_get(CS_PIN)==0) && (gpio_get(WR_PIN)==0)) {
				if ((addr & 0xff)>=0x80) {
					romlatch=((~(pins & DATA_PIN_MASK)>>D0_PIN)&7);
				}	
			} else {
			if (gpio_get(P10_PIN)==0) {
				bank=romlatch;
			} else {
				bank=0;
			}
				if (gpio_get(PSEN_PIN)==0) {
					SET_DATA_MODE_OUT;
    				gpio_put_masked(DATA_PIN_MASK,(rom_table[bank][addr])<<D0_PIN);
				}
			} 
		 	SET_DATA_MODE_IN;
		  //}
		}
		break;
		case 4:  // 3 KB pages: 3/6/12 KB (KTAA, homebrew)
        while(1) {	
	    	pins=gpio_get_all();
	        addr = (pins & 0b0111111111111);  
			bank=3-((gpio_get(P10_PIN)+(gpio_get(P11_PIN)*2)));
	   		
			if (gpio_get(PSEN_PIN)==0) {
				SET_DATA_MODE_OUT;
    			gpio_put_masked(DATA_PIN_MASK,(rom_table[bank][addr])<<D0_PIN);
			}
		 SET_DATA_MODE_IN;
		}
		break;
	  case 5: {  // C7010 Chess module (2K cart ROM + Z80 emulated on core0)
		// P11 low = Z80 reset; P10 and P14 low = latch access
		// MOVX write, A7=1      -> latch1 (Videopac -> Z80)
		// MOVX read, A7=A5=1    -> latch0 (Z80 -> Videopac)
		bool rd, rd_prev = false, wr, wr_prev = false, rst, rst_prev = false;
		bool rda, rda_prev = false, rda_drv = false, wra, wra_prev = false;
		uint32_t rda_pins = 0, wra_pins = 0;
		uint8_t wr_data = 0xff;
        while(1) {
	    	pins=gpio_get_all();
	        addr = (pins & 0b0111111111111);
			bank = (pins & P10_PIN_MASK) ? 0 : 1;
			rd = false;
			wr = false;
			if (!(pins & PSEN_PIN_MASK)) {
				SET_DATA_MODE_OUT;
    			gpio_put_masked(DATA_PIN_MASK,(rom_table[bank][addr])<<D0_PIN);
			} else if (!(pins & (P10_PIN_MASK | CS_PIN_MASK))) {
				if (!(pins & WR_PIN_MASK)) {
					// like the 74LS374 of the module: keep the last sample, publish it at the end of /WR
					// (at the start of the pulse the bus can still carry the address or a transition)
					if (addr & 0x80) { wr_data = (pins & DATA_PIN_MASK) >> D0_PIN; wr = true; }
				} else if ((pins & NOTCS_PIN_MASK) && ((addr & 0xa0) == 0xa0)) {
					SET_DATA_MODE_OUT;
					gpio_put_masked(DATA_PIN_MASK, mod_latch0 << D0_PIN);
					rd = true;
				}
			}
			if (rd_prev && !rd) { mod_pend0 = 0; diag_adv(3); diag_adv(5); }   // latch0 has been read
			rd_prev = rd;
			if (wr_prev && !wr) { mod_latch1 = wr_data; diag_adv(2); if (wr_data == 0x01) diag_adv(6); }
			wr_prev = wr;
			rst = !(pins & P11_PIN_MASK);
			if (rst && !rst_prev) { mod_reset_req = 1; diag_adv(1); }
			rst_prev = rst;
			mod_reset = rst;
#if C7010_BUSLOG
			// bus logger: every MOVX read (pin E high) / write (WR low), whatever the address
			rda = (pins & PSEN_PIN_MASK) && (pins & WR_PIN_MASK) && (pins & NOTCS_PIN_MASK);
			wra = (pins & PSEN_PIN_MASK) && !(pins & WR_PIN_MASK);
			if (rda) { rda_pins = pins; rda_drv = rd; }
			else if (rda_prev) log_put(log_entry(rda_pins, rda_drv ? mod_latch0 : (rda_pins & DATA_PIN_MASK) >> D0_PIN, false, rda_drv));
			if (wra) wra_pins = pins;
			else if (wra_prev) log_put(log_entry(wra_pins, (wra_pins & DATA_PIN_MASK) >> D0_PIN, true, false));
			rda_prev = rda;
			wra_prev = wra;
#endif
		 	SET_DATA_MODE_IN;
		}
	  }
		break;
	  case 6: {  // C7420 Home Computer Module / BASIC (2K cart ROM + Z80 emulated on core0)
		// P10 low = Z80 INT, P10 and P11 low = Z80 reset, T0 = latch0 pending
		// MOVX write with P14 low, A7=1            -> latch1
		// MOVX read  with P11 low, A7=A5=1         -> latch0
		bool rd, rd_prev = false, wr, wr_prev = false, intl, int_prev = false, rst, rst_prev = false;
		uint8_t wr_data = 0xff;
		gpio_set_dir(TD_PIN, GPIO_OUT);
        while(1) {
	    	pins=gpio_get_all();
	        addr = (pins & 0b0111111111111);
			bank = (pins & P10_PIN_MASK) ? 0 : 1;
			rd = false;
			wr = false;
			if (!(pins & PSEN_PIN_MASK)) {
				SET_DATA_MODE_OUT;
    			gpio_put_masked(DATA_PIN_MASK,(rom_table[bank][addr])<<D0_PIN);
			} else if (!(pins & WR_PIN_MASK)) {
				if (!(pins & CS_PIN_MASK) && (addr & 0x80)) { wr_data = (pins & DATA_PIN_MASK) >> D0_PIN; wr = true; }
			} else if ((pins & NOTCS_PIN_MASK) && !(pins & P11_PIN_MASK) && ((addr & 0xa0) == 0xa0)) {
				SET_DATA_MODE_OUT;
				gpio_put_masked(DATA_PIN_MASK, mod_latch0 << D0_PIN);
				rd = true;
			}
			if (rd_prev && !rd) { mod_pend0 = 0; diag_adv(3); diag_adv(6); }   // latch0 has been read
			rd_prev = rd;
			if (wr_prev && !wr) { mod_latch1 = wr_data; diag_adv(7); }   // latch on the end of /WR
			wr_prev = wr;
			gpio_put(TD_PIN, mod_pend0);
			intl = !(pins & P10_PIN_MASK);
			rst  = !(pins & (P10_PIN_MASK | P11_PIN_MASK));
			if (intl && !int_prev) mod_int_req = 1;
			if (rst && !rst_prev) { mod_reset_req = 1; diag_adv(1); }
			int_prev = intl;
			rst_prev = rst;
			mod_int   = intl;
			mod_reset = rst;
		 	SET_DATA_MODE_IN;
		}
	  }
		break;
	}
}
#pragma GCC pop_options

////////////////////////////////////////////////////////////////////////////////////
//                     C7010 / C7420 module emulation (Z80 on core0)
////////////////////////////////////////////////////////////////////////////////////
//
// The Z80 ROM and RAM live in the 'files' buffer (64 KB), which is only needed
// for the directory listing and is free once a game has been chosen.
//   files[0x0000..0x3fff]  Z80 ROM (8 KB chess / 16 KB basic)
//   files[0x4000..0xbfff]  Z80 RAM (2 KB chess / 16 or 32 KB basic)
//   files[0xc000..0xc3ff]  0xFF page for unmapped addresses

#define Z80_ROM   (&files[0x0000])
#define Z80_RAM   (&files[0x4000])
#define Z80_FF    (&files[0xc000])

// 1 = unofficial 32 KB expansion of the C7420 (the BASIC still starts with 16 KB:
//     enable the extra memory with CLEAR 50,-2); 0 = original 16 KB
#define C7420_RAM_32K 1

// 1 = during CSAVE the Z80 is not slowed down to its original speed, so saving takes
//     a few seconds (the tape timing is counted in Z80 T-states, so the BASIC does not
//     notice). Not used for CLOAD: while loading the BASIC prints "Found:" through the
//     Videopac, which answers in real time, and a faster Z80 would let the tape run
//     past the start of the program. 0 = real speed also for saving
#define TAPE_TURBO 1

// 1 = the Pico LED shows how far the Videopac <-> Z80 handshake got (debug)
#define MODULE_DIAG_LED 0

// Virtual cassette: buffer in new_rom_table (32 KB, free once the game is running);
// files are kept in /BASIC on the PicoPAC disk as name.bas text listings (O2EM format)
uint8_t *tape_buf = (uint8_t *)new_rom_table;
#define TAPE_DIR        "/BASIC"
#define TAPE_MAX_FILES  64

static z80_t z80cpu;

// Real-time synchronisation: the Videopac and the Z80 exchange bytes through
// the latches with handshakes only a few microseconds apart, so the emulated
// Z80 must never run ahead of the original CPU. The emulated time of the Z80
// is base_us + (cycles - base_cyc) / MHz; before every I/O access (and after
// every short slice) we wait until real time has caught up.
static uint32_t sync_base_us, sync_base_cyc;
static uint32_t us_per_cyc_q24;              // microseconds per T-state, 8.24 fixed point

static inline void __not_in_flash_func(z80_sync)(int extra_cycles) {
#if TAPE_TURBO
	if (new_bank_type == 6 && tape_state() == TAPE_RECORD) {   // CSAVE running: full speed, keep the time base current
		sync_base_us = time_us_32();
		sync_base_cyc = z80cpu.cycles + extra_cycles;
		return;
	}
#endif
	uint32_t dc = z80cpu.cycles + extra_cycles - sync_base_cyc;
	uint32_t target = sync_base_us + (uint32_t)(((uint64_t)dc * us_per_cyc_q24) >> 24);
	int32_t ahead = (int32_t)(target - time_us_32());
	if (ahead > 0) {
		while ((int32_t)(time_us_32() - target) < 0) tight_loop_contents();
	} else if (ahead < -10000) {             // more than 10 ms late: resync
		sync_base_us = time_us_32();
		sync_base_cyc = z80cpu.cycles;
	}
	if (dc > 0x1000000) {                    // keep the multiplication small
		sync_base_us = target;
		sync_base_cyc += dc;
	}
}

uint8_t __not_in_flash_func(z80_in)(uint16_t port) {
	z80_sync(8);                                          // the bus read happens near the end of the instruction
	if (new_bank_type == 5) {                             // chess: any port reads latch1
		uint8_t v = mod_latch1;
		static uint8_t last_in = 0xff;
#if C7010_BUSLOG
		if (v != last_in) { zlog_put(0x100 | v); last_in = v; }
#endif
		switch (v) {
			case 0x01: diag_adv(7); break;
			case 0xf3: diag_adv(8); break;
			case 0xf4: diag_adv(9); break;
			case 0xf7: diag_adv(10); break;
		}
		return v;
	}
	uint8_t d = 0;
	if (!(port & 0x80)) d |= mod_latch1;                  // A7 low: input latch
	if (!(port & 0x40)) d |= (mod_pend0 ^ 1) | tape_in(z80cpu.cycles + 8);   // A6 low: d0 = latch0 free, d6/d7 = cassette
	return d;
}

void __not_in_flash_func(z80_out)(uint16_t port, uint8_t v) {
	z80_sync(8);
	if (new_bank_type == 5 || !(port & 0x80)) {           // chess: any port / basic: A7 low
		mod_latch0 = v;
		__dmb();
		mod_pend0 = 1;
		if (new_bank_type == 5) {
			if (v != 0xff) diag_adv(4);
			if (v == 0x01) diag_adv(11);
#if C7010_BUSLOG
			zlog_put(0x200 | v);
			if (v != 0xff && log_state == 0) { log_stop_at = log_n + LOG_AFTER; log_state = 1; }
#endif
		}
		else { diag_adv(2); diag_adv(5); }
	}
	if (new_bank_type == 6 && !(port & 0x40))             // basic, A6 low: cassette data / clock / motor
		tape_out(v, z80cpu.cycles + 8);
}

// ---- Virtual cassette: file side (core0, between Z80 slices) --------------------
// CSAVE "name": the program is written as a text listing to /BASIC/name.bas,
// in the same format as the O2EM emulator (first line: ' address: ... name: ...).
// If the recording is not a BASIC program it is kept as raw tape bytes (name.tap).
// CLOAD "name": /BASIC/name.bas (text) or name.tap / old binary .bas is played;
// with no name, or a name that is not there, all the files of /BASIC are played
// one after the other like a real tape (the BASIC shows "Found:" / "Skip:").
static FATFS tape_fs;
static FIL tape_fil;
static char tape_list[TAPE_MAX_FILES][32];
static int tape_list_n, tape_list_pos;
static char tape_line[512];

static bool tape_mount(void) {
	if (!fatfs_is_mounted()) mount_fatfs_disk();
	return f_mount(&tape_fs, "", 1) == FR_OK;
}

static void tape_emit(const char *line, void *ctx) {
	UINT bw;
	f_write((FIL *)ctx, line, strlen(line), &bw);
	f_write((FIL *)ctx, "\r\n", 2, &bw);
}

static void tape_save(uint32_t n) {
	char name[TAPE_NAME_LEN + 1], path[48];
	UINT bw;
	tape_recording_name_case(name, sizeof name);
	if (!name[0]) strcpy(name, "noname");
	if (!tape_mount()) return;
	f_mkdir(TAPE_DIR);
	snprintf(path, sizeof path, TAPE_DIR "/%s.bas", name);
	if (f_open(&tape_fil, path, FA_WRITE | FA_CREATE_ALWAYS) == FR_OK) {
		bool ok = tape_to_text(tape_buf, n, tape_emit, &tape_fil);
		f_close(&tape_fil);
		if (!ok) {                     // not a BASIC program: keep the raw tape bytes
			f_unlink(path);
			snprintf(path, sizeof path, TAPE_DIR "/%s.tap", name);
			if (f_open(&tape_fil, path, FA_WRITE | FA_CREATE_ALWAYS) == FR_OK) {
				f_write(&tape_fil, tape_buf, n, &bw);
				f_close(&tape_fil);
			}
		}
	}
	f_mount(0, "", 1);
}

// load a file of /BASIC into tape_buf as a tape image, returns its size (0 = error)
static uint32_t tape_load_file(const char *fname) {
	char path[48], base[32];
	UINT br = 0;
	uint32_t n = 0;
	if (!tape_mount()) return 0;
	snprintf(path, sizeof path, TAPE_DIR "/%s", fname);
	if (f_open(&tape_fil, path, FA_READ) == FR_OK) {
		uint8_t first = 0;
		f_read(&tape_fil, &first, 1, &br);
		f_lseek(&tape_fil, 0);
		if (br == 1 && first == 0xFF) {                    // raw tape bytes (CSAVE of earlier versions, .tap)
			if (f_read(&tape_fil, tape_buf, TAPE_MAX, &br) == FR_OK) n = br;
		} else {                                           // text listing (O2EM format)
			strncpy(base, fname, sizeof base - 1);
			base[sizeof base - 1] = 0;
			char *dot = strrchr(base, '.');
			if (dot) *dot = 0;
			tape_text_begin(base);
			while (f_gets(tape_line, sizeof tape_line, &tape_fil)) tape_text_line(tape_line);
			n = tape_text_end();
		}
		f_close(&tape_fil);
	}
	f_mount(0, "", 1);
	return n;
}

// first 6 characters of the file name without extension, upper case (as compared by the BASIC)
static void tape_file_key(const char *fname, char *key) {
	int n = 0;
	for (const char *c = fname; *c && *c != '.' && n < TAPE_NAME_LEN; c++)
		key[n++] = (*c >= 'a' && *c <= 'z') ? *c - 32 : *c;
	key[n] = 0;
}

static void tape_start_load(void) {
	char want[TAPE_NAME_LEN + 1], key[TAPE_NAME_LEN + 1];
	static DIR dir;
	static FILINFO fi;
	// name given to CLOAD: Z80 address 8789h (after the quote)
	tape_clean_name(Z80_RAM + 0x0789, 16, want, sizeof want);
	tape_list_n = 0;
	tape_list_pos = 0;
	if (tape_mount()) {
		if (f_opendir(&dir, TAPE_DIR) == FR_OK) {
			while (tape_list_n < TAPE_MAX_FILES && f_readdir(&dir, &fi) == FR_OK && fi.fname[0]) {
				if (fi.fattrib & (AM_DIR | AM_HID | AM_SYS)) continue;
				char *dot = strrchr(fi.fname, '.');
				if (!dot || (strcasecmp(dot, ".BAS") != 0 && strcasecmp(dot, ".TAP") != 0)) continue;
				if (strlen(fi.fname) >= sizeof tape_list[0]) continue;
				strcpy(tape_list[tape_list_n], fi.fname);
				tape_file_key(fi.fname, key);
				if (want[0] && strcmp(key, want) == 0) {   // the requested program: play only that
					strcpy(tape_list[0], fi.fname);
					tape_list_n = 1;
					break;
				}
				tape_list_n++;
			}
			f_closedir(&dir);
		}
		f_mount(0, "", 1);
	}
	uint32_t n = tape_list_n ? tape_load_file(tape_list[0]) : 0;
	tape_list_pos = 1;
	tape_play(n, 200000);              // ~56 ms of silence, then leader + data
}

static void tape_service(void) {
	uint32_t n = tape_take_recording();
	if (n) tape_save(n);
	if (tape_state() == TAPE_PLAY_REQUEST) tape_start_load();
	if (tape_play_done() && tape_list_pos < tape_list_n) {
		uint32_t len = tape_load_file(tape_list[tape_list_pos++]);
		tape_play(len, 3547000);       // 1 s between two programs
	}
}

// Write the bus log to /buslog.txt (called on core0 when the log is frozen).
// core1 keeps serving the cartridge from RAM while the flash is written.
static void log_dump(void) {
	static FATFS fs;
	static FIL fil;
	static char line[96];
	UINT bw;
	if (!fatfs_is_mounted()) mount_fatfs_disk();
	if (f_mount(&fs, "", 1) != FR_OK) return;
	if (f_open(&fil, "/buslog.txt", FA_WRITE | FA_CREATE_ALWAYS) != FR_OK) { f_mount(0, "", 1); return; }
	uint32_t n = log_n;
	uint32_t first = (n > LOG_SIZE) ? n - LOG_SIZE : 0;
	uint32_t zn = zlog_n;
	uint32_t zi = (zn > ZLOG_SIZE) ? zn - ZLOG_SIZE : 0;
	int len = snprintf(line, sizeof line, "PicoPAC2 bus log C7010 - %lu bus events, %lu Z80 events\r\n", (unsigned long)(n - first), (unsigned long)(zn - zi));
	f_write(&fil, line, len, &bw);
	len = snprintf(line, sizeof line, "time_us   type addr data P10 P11 P14 drv\r\n");
	f_write(&fil, line, len, &bw);
	uint32_t t0 = (n > first) ? log_t[first & LOG_MASK] : 0;
	// Z80 events older than the first bus event (e.g. the keys typed before ENTER): negative times
	while (zi < zn && (int32_t)(zlog_t[zi & (ZLOG_SIZE - 1)] - t0) < 0) {
		uint32_t k = zi & (ZLOG_SIZE - 1);
		len = snprintf(line, sizeof line, "%9ld  Z80 %s %02X\r\n", (long)(int32_t)(zlog_t[k] - t0),
		               (zlog_ev[k] & 0x200) ? "OUT" : "IN ", (unsigned)(zlog_ev[k] & 0xff));
		f_write(&fil, line, len, &bw);
		zi++;
	}
	for (uint32_t i = first; i < n; i++) {
		uint32_t e = log_ev[i & LOG_MASK], t = log_t[i & LOG_MASK];
		while (zi < zn && (int32_t)(zlog_t[zi & (ZLOG_SIZE - 1)] - t) <= 0) {
			uint32_t k = zi & (ZLOG_SIZE - 1);
			len = snprintf(line, sizeof line, "%9lu  Z80 %s %02X\r\n", (unsigned long)(zlog_t[k] - t0),
			               (zlog_ev[k] & 0x200) ? "OUT" : "IN ", (unsigned)(zlog_ev[k] & 0xff));
			f_write(&fil, line, len, &bw);
			zi++;
		}
		len = snprintf(line, sizeof line, "%9lu  %s   %02X   %02X   %d   %d   %d   %d\r\n", (unsigned long)(t - t0),
		               (e & 0x80000000u) ? "WR" : "RD", (unsigned)(e & 0xff), (unsigned)((e >> 8) & 0xff),
		               (int)((e >> 16) & 1), (int)((e >> 17) & 1), (int)((e >> 18) & 1), (int)((e >> 30) & 1));
		f_write(&fil, line, len, &bw);
	}
	while (zi < zn) {
		uint32_t k = zi & (ZLOG_SIZE - 1);
		len = snprintf(line, sizeof line, "%9lu  Z80 %s %02X\r\n", (unsigned long)(zlog_t[k] - t0),
		               (zlog_ev[k] & 0x200) ? "OUT" : "IN ", (unsigned)(zlog_ev[k] & 0xff));
		f_write(&fil, line, len, &bw);
		zi++;
	}
	f_close(&fil);
	f_mount(0, "", 1);
}

static bool led_blink(struct repeating_timer *t) {
	static int phase = 0;                    // 250 ms ticks
	if (log_state == 3) { gpio_put(LED_PIN, phase & 1); phase++; return true; }   // log written: fast blink
	int n = diag_step;
	int len = 2 * n + 6;                     // n blinks + 1.5 s pause
	bool on = (phase < 2 * n) && !(phase & 1);
	gpio_put(LED_PIN, on);
	if (++phase >= len) phase = 0;
	return true;
}

void __not_in_flash_func(module_run)(void) {
	int type = new_bank_type;
	uint32_t hz = (type == 5) ? 4433619 : 3547000;
	us_per_cyc_q24 = (uint32_t)((1000000ULL << 24) / hz);

	memset(Z80_FF, 0xff, 1024);
	memset(Z80_RAM, 0, 0x8000);
	for (int p = 0; p < 64; p++) { z80_rmap[p] = Z80_FF; z80_wmap[p] = NULL; }
	if (type == 5) {
		for (int p = 0; p < 8; p++) z80_rmap[p] = Z80_ROM + p * 1024;          // 0000-1FFF ROM
		for (int p = 56; p < 64; p++)                                           // E000-E7FF RAM, mirrored up to FFFF
			z80_rmap[p] = z80_wmap[p] = Z80_RAM + (p & 1) * 1024;
	} else {
		for (int p = 0; p < 16; p++) z80_rmap[p] = Z80_ROM + p * 1024;         // 0000-3FFF ROM
		int ramend = C7420_RAM_32K ? 64 : 48;                                   // 8000-BFFF (or FFFF) RAM
		for (int p = 32; p < ramend; p++) z80_rmap[p] = z80_wmap[p] = Z80_RAM + (p - 32) * 1024;
	}

#if MODULE_DIAG_LED || C7010_BUSLOG
	// diagnostic LED: blinks diag_step times every ~3 s (see diag_adv)
	gpio_init(LED_PIN);
	gpio_set_dir(LED_PIN, GPIO_OUT);
	static struct repeating_timer led_timer;
	add_repeating_timer_ms(250, led_blink, NULL, &led_timer);
#endif

	z80_init();
	z80_reset(&z80cpu);
	sync_base_us = time_us_32();
	sync_base_cyc = 0;
	uint8_t ack = 0;
	while (1) {
		if (mod_reset_req || mod_reset) {
			while (mod_reset) tight_loop_contents();
			z80_reset(&z80cpu);
			tape_reset();
			ack = z80cpu.int_ack;
			mod_reset_req = 0;
			mod_int_req = 0;
			sync_base_us = time_us_32();
			sync_base_cyc = 0;
			continue;
		}
		if (type == 6) {
			// INT: level from P10, plus the latched pulse until the Z80 accepts it
			z80cpu.int_line = mod_int | mod_int_req;
			z80_run(&z80cpu, 16);            // ~4 us slices
			if (z80cpu.int_ack != ack) { ack = z80cpu.int_ack; mod_int_req = 0; diag_adv(4); }
			if (tape_state() != TAPE_IDLE || tape_play_done()) tape_service();
			else { uint32_t n = tape_take_recording(); if (n) tape_save(n); }
		} else {
			z80_run(&z80cpu, 16);
			if (log_state == 2) {            // log complete: save it, then carry on
				log_dump();
				log_state = 3;
				sync_base_us = time_us_32();
				sync_base_cyc = z80cpu.cycles;
			}
		}
		z80_sync(0);
	}
}
////////////////////////////////////////////////////////////////////////////////////
//                     MENU Reset
////////////////////////////////////////////////////////////////////////////////////    

void reset() {
   
 //multicore_lockout_start_blocking();	

  while (gpio_get(PSEN_PIN)==0) {
  SET_DATA_MODE_OUT;
  gpio_put_masked(DATA_PIN_MASK,0x84<<D0_PIN);
 	}
  SET_DATA_MODE_IN;
 while (gpio_get(PSEN_PIN)==0) {
  SET_DATA_MODE_OUT;
  gpio_put_masked(DATA_PIN_MASK,0x00<<D0_PIN);
 	}
  SET_DATA_MODE_IN;
 
  sleep_ms(5);
 
  while (gpio_get(PSEN_PIN)==0) {
  SET_DATA_MODE_OUT;
  gpio_put_masked(DATA_PIN_MASK,0x84<<D0_PIN);
  }
  SET_DATA_MODE_IN;
  while (gpio_get(PSEN_PIN)==0) {
  SET_DATA_MODE_OUT;
  gpio_put_masked(DATA_PIN_MASK,0x00<<D0_PIN);
 	}
  SET_DATA_MODE_IN;
 
  while (gpio_get(PSEN_PIN)==0) {
  SET_DATA_MODE_OUT;
  gpio_put_masked(DATA_PIN_MASK,0x84<<D0_PIN);
  }
  SET_DATA_MODE_IN;
  while (gpio_get(PSEN_PIN)==0) {
  SET_DATA_MODE_OUT;
  gpio_put_masked(DATA_PIN_MASK,0x00<<D0_PIN);
 	}
  SET_DATA_MODE_IN;

}       

////////////////////////////////////////////////////////////////////////////////////

static const unsigned char chartable [128] = 
  { 0x3F, 0x3F, 0x3F, 0x3F, 0x3F, 0x3F, 0x3F, 0x3F, 0x3F, 0x3F, // 0..9
    0x3F, 0x3F, 0x3F, 0x3F, 0x3F, 0x3F, 0x3F, 0x3F, 0x3F, 0x3F, // 10..19
    0x3F, 0x3F, 0x3F, 0x3F, 0x3F, 0x3F, 0x3F, 0x3F, 0x3F, 0x3F, // 20..29
    0x3F, 0x3F, 0x0C, 0x3F, 0x3F, 0x3F, 0x0B, 0x3E, 0x10, 0x3F, // 30..39
    0x2E, 0x3B, 0x29, 0x10, 0x27, 0x28, 0x27, 0x2A, 0x00, 0x01, // 40..49 
    0x02, 0x03, 0x04, 0x05, 0x06, 0x07, 0x08, 0x09, 0x0A, 0x0A, // 50..59
    0x3F, 0x2B, 0x3F, 0x0D, 0x3F, 0x20, 0x25, 0x23, 0x1A, 0x12, // 60..69
    0x1B, 0x1C, 0x1d, 0x16, 0x1E, 0x1F, 0x0E, 0x26, 0x2D, 0x17, // 70..79
    0x0F, 0x18, 0x13, 0x19, 0x14, 0x15, 0x24, 0x11, 0x22, 0x2C, // 80..89
    0x21, 0x3F, 0x3B, 0x3F, 0x3F, 0x28, 0x3F, 0x20, 0x25, 0x23, // 90..99
    0x1A, 0x12, 0x1B, 0x1C, 0x1d, 0x16, 0x1E, 0x1F, 0x0E, 0x26, // 100..109
    0x2D, 0x17, 0x0F, 0x18, 0x13, 0x19, 0x14, 0x15, 0x24, 0x11, // 110..119
    0x22, 0x2C, 0x21, 0x2E, 0x2E, 0x3B, 0x3F, 0x3F};            // 120..127
    
char ASCII_to_VP(char c){
   if (c <128) {
      return chartable[c];
   } else {
      return 0x3F;
   }
  
}

///////////////////////
typedef struct {
	char isDir;
	char filename[13];
	char long_filename[32];
	char full_path[210];
} DIR_ENTRY;	// 256 bytes = 256 entries in 64k

int num_dir_entries = 0; // how many entries in the current directory

int entry_compare(const void* p1, const void* p2)
{
	DIR_ENTRY* e1 = (DIR_ENTRY*)p1;
	DIR_ENTRY* e2 = (DIR_ENTRY*)p2;
	if (e1->isDir && !e2->isDir) return -1;
	else if (!e1->isDir && e2->isDir) return 1;
	else return strcasecmp(e1->long_filename, e2->long_filename);
}

char *get_filename_ext(char *filename) {
    char *dot = strrchr(filename, '.');
    if(!dot || dot == filename) return "";
    return dot + 1;
}

int is_valid_file(char *filename) {
	char *ext = get_filename_ext(filename);
	// only cartridge images (the old test accepted any extension but "CV", so files like
	// buslog.txt or the cassette files would have appeared in the menu)
	if (strcasecmp(ext, "BIN") == 0 || strcasecmp(ext, "ROM") == 0)
		return 1;
	return 0;
}

FILINFO fno;
char search_fname[FF_LFN_BUF + 1];

// polyfill :-)
char *stristr(const char *str, const char *strSearch) {
    char *sors, *subs, *res = NULL;
    if ((sors = strdup (str)) != NULL) {
        if ((subs = strdup (strSearch)) != NULL) {
            res = strstr (strlwr (sors), strlwr (subs));
            if (res != NULL)
                res = (char*)str + (res - sors);
            free (subs);
        }
        free (sors);
    }
    return res;
}

int scan_files(char *path, char *search)
{
    FRESULT res;
    DIR dir;
    UINT i;

	res = f_opendir(&dir, path);
	if (res == FR_OK) {
		for (;;) {
			if (num_dir_entries == 255) break;
			res = f_readdir(&dir, &fno);
			if (res != FR_OK || fno.fname[0] == 0) break;
			if (fno.fattrib & (AM_HID | AM_SYS)) continue;
			if (fno.fattrib & AM_DIR) {
				i = strlen(path);
				strcat(path, "/");
				if (fno.altname[0])	// no altname when lfn is 8.3
					strcat(path, fno.altname);
				else
					strcat(path, fno.fname);
				if (strlen(path) >= 210) continue;	// no more room for path in DIR_ENTRY
				res = scan_files(path, search);
				if (res != FR_OK) break;
				path[i] = 0;
			}
			else if (is_valid_file(fno.fname))
			{
				char *match = stristr(fno.fname, search);
				if (match) {
					DIR_ENTRY *dst = (DIR_ENTRY *)&files[0];
					dst += num_dir_entries;
					// fill out a record
					dst->isDir = (match == fno.fname) ? 1 : 0;	// use this for a "score"
					strncpy(dst->long_filename, fno.fname, 31);
					dst->long_filename[31] = 0;
					// 8.3 name
					if (fno.altname[0])
						strcpy(dst->filename, fno.altname);
					else {	// no altname when lfn is 8.3
						strncpy(dst->filename, fno.fname, 12);
						dst->filename[12] = 0;
					}
					// full path for search results
					strcpy(dst->full_path, path);

					num_dir_entries++;
				}
			}
		}
		f_closedir(&dir);
	}
	return res;
}

int search_directory(char *path, char *search) {
	char pathBuf[256];
	strcpy(pathBuf, path);
	num_dir_entries = 0;
	int i;
	FATFS FatFs;
	if (f_mount(&FatFs, "", 1) == FR_OK) {
		if (scan_files(pathBuf, search) == FR_OK) {
			// sort by score, name
			qsort((DIR_ENTRY *)&files[0], num_dir_entries, sizeof(DIR_ENTRY), entry_compare);
			DIR_ENTRY *dst = (DIR_ENTRY *)&files[0];
			// re-set the pointer back to 0
			for (i=0; i<num_dir_entries; i++)
				dst[i].isDir = 0;
			return 1;
		}
	}
	strcpy(errorBuf, "Problem searching flash");
	return 0;
}


int read_directory(char *path) {
	int ret = 0;
	num_dir_entries = 0;
	DIR_ENTRY *dst = (DIR_ENTRY *)&files[0];

    if (!fatfs_is_mounted())
       mount_fatfs_disk();

	FATFS FatFs;
	if (f_mount(&FatFs, "", 1) == FR_OK) {
		DIR dir;
		if (f_opendir(&dir, path) == FR_OK) {
			while (num_dir_entries < 255) {
				if (f_readdir(&dir, &fno) != FR_OK || fno.fname[0] == 0)
					break;
				if (fno.fattrib & (AM_HID | AM_SYS))
					continue;
				dst->isDir = fno.fattrib & AM_DIR ? 1 : 0;
				if (!dst->isDir && !is_valid_file(fno.fname)) continue;
				if (!dst->isDir && strncasecmp(fno.fname, "selectgame", 10) == 0) continue;
				// copy file record to first ram block
				// long file name
				strncpy(dst->long_filename, fno.fname, 31);
				dst->long_filename[31] = 0;
				// 8.3 name
				if (fno.altname[0])
		            strcpy(dst->filename, fno.altname);
				else {	// no altname when lfn is 8.3
					strncpy(dst->filename, fno.fname, 12);
					dst->filename[12] = 0;
				}
				dst->full_path[0] = 0; // path only for search results
	            dst++;
				num_dir_entries++;
			}
			f_closedir(&dir);
		}
		else
			strcpy(errorBuf, "Can't read directory");
		f_mount(0, "", 1);
		qsort((DIR_ENTRY *)&files[0], num_dir_entries, sizeof(DIR_ENTRY), entry_compare);
		ret = 1;
	}
	else
		strcpy(errorBuf, "Can't read flash memory");
	return ret;
}


int filesize(char *filename) {
    if (!fatfs_is_mounted())
       mount_fatfs_disk();

	FATFS FatFs;
	int car_file = 0;
	UINT br = 0;
	if (f_mount(&FatFs, "", 1) != FR_OK) {
		error(1);
		return 0;
	}

	FIL fil;
	if (f_open(&fil, filename, FA_READ) != FR_OK) {
		sleep_ms(100);
		error(2);
		goto cleanup;
	}



	int byteslong = f_size(&fil);
	romsize=byteslong;

closefile:
	f_close(&fil);
cleanup:
	f_mount(0, "", 1);

	return byteslong;
}



/* load file in  ROM (rom_table) */

int load_file(char *filename) {
	FATFS FatFs;
	UINT br = 0;
	UINT bw = 0;
    int l,nb;
    
			memset(rom_table,0,1024*8*4);
	
	l=filesize(filename);
	
    
	
	if (f_mount(&FatFs, "", 1) != FR_OK) {
		error(1);
	}

	nb = l/2048;   // nb = number of banks, l=file size)
	
	bank_type=0;
	if (nb==4) bank_type=1;
	if (nb>4) bank_type=3;
	
	FIL fil;
	if (f_open(&fil, filename, FA_READ) != FR_OK) {
		error(6);
	}
	

	// read the file to flash RAM
	
		for (int i = nb - 1; i >= 0; i--) {
        	if (f_read(&fil,&rom_table[i][1024], 2048, &br)!= FR_OK) {
				error(9);
			}
	    	memcpy(&rom_table[i][3072], &rom_table[i][2048], 1024); /* simulate missing A10 */
    	}
            // mirror ROM in higher banks
    if (nb<2) memcpy(&rom_table[1],&rom_table[0],4096);
    if (nb<4) memcpy(&rom_table[2],&rom_table[0],8192);

closefile:
	f_close(&fil);
	    
cleanup:
	f_mount(0, "", 1);

	return br;
}

// VP31/VP40 PCB (Musician, 4 in 1 Row): 4 KB image = 1 KB data ROM read with MOVX +
// 3 KB program ROM. Size alone cannot tell it from a normal 4 KB cart: use the CRC
// of the known dumps (same list as O2EM-NG / MAME o2_4in1).
static uint32_t crc32_buf(const uint8_t *p, uint32_t n) {
	uint32_t c = 0xffffffffu;
	while (n--) {
		c ^= *p++;
		for (int k = 0; k < 8; k++) c = (c >> 1) ^ (0xedb88320u & -(c & 1));
	}
	return ~c;
}

static uint32_t crc32_file(FIL *fil, int size) {      // whole file, then back to 0
	uint8_t *tmp = &new_rom_table[7][0];          // scratch, overwritten by the load
	uint32_t c = 0xffffffffu;
	UINT br = 0;
	for (int done = 0; done < size; done += br) {
		int n = size - done > 4096 ? 4096 : size - done;
		if (f_read(fil, tmp, n, &br) != FR_OK || br == 0) break;
		for (UINT i = 0; i < br; i++) {
			c ^= tmp[i];
			for (int k = 0; k < 8; k++) c = (c >> 1) ^ (0xedb88320u & -(c & 1));
		}
	}
	f_lseek(fil, 0);
	return ~c;
}

static int is_vp31_vp40(FIL *fil, const char *base, int size) {
	if (size != 4096) return 0;
	if (!strcasecmp(base, "vp_40.bin") || !strcasecmp(base, "vp_31.bin") ||
	    !strcasecmp(base, "4inarow.bin"))
		return 1;
	uint8_t *tmp = &new_rom_table[7][0];          // scratch, overwritten by the load
	UINT br = 0;
	if (f_read(fil, tmp, 4096, &br) != FR_OK || br != 4096) { f_lseek(fil, 0); return 0; }
	f_lseek(fil, 0);
	uint32_t crc = crc32_buf(tmp, 4096);
	return crc == 0x3bfef56bu ||    // VP40 4 in 1 Row (Europe)
	       crc == 0x9b5e9356u ||    // VP40 4 en 1 Ligne (France)
	       crc == 0xafb23f89u;      // VP31 Musician (Europe)
}

int load_newfile(char *filename) {
	FATFS FatFs;
	UINT br = 0;
	UINT bw = 0;
    int l,nb;
    
	memset(new_rom_table,0,1024*8*4);
	
	l=filesize(filename);
	
	if (f_mount(&FatFs, "", 1) != FR_OK) {
		error(1);
	}

	FIL fil;
	if (f_open(&fil, filename, FA_READ) != FR_OK) {
		error(4);
	}
    
	nb = l/2048;   // nb = number of banks, l=file size)
	const char *base = strrchr(filename, '/');
	base = base ? base + 1 : filename;
		
    if (is_vp31_vp40(&fil, base, l)) {  // 3k games (VP31/VP40 PCB)
	        new_bank_type=2;
			if (f_read(&fil, &extROM[0], 1024, &br) != FR_OK) {
              // error(5);
            }
            if (f_read(&fil, &new_rom_table[0][1024], 3072, &br) != FR_OK) {
               // error(7);
            } 	
	} else if (l == 12288 && !strstr(base, "ktaa") && !strstr(base, "KTAA") &&
	           crc32_file(&fil, l) != 0x4e2cc6d3u) {
		// 12 KB Videopac+ carts (VP55+ Neutron Star, VP58+ Air Battle): "Rally" PCB like
		// the 16 KB ones. As MAME (o2_rally, rom + reload at 1000h) the 16 KB image is
		// file[0000-0FFF] + file[0000-2FFF]: 2 KB bank k = file bank 0,1,0,1,2,3,4,5.
		new_bank_type = 3;
		for (int j = 0; j < 6; j++) {
			int b = 7 - (j + 2);                  // rom_table index of image bank j+2
			if (f_read(&fil, &new_rom_table[b][1024], 2048, &br) != FR_OK) {
				error(7);
			}
			memcpy(&new_rom_table[b][3072], &new_rom_table[b][2048], 1024); /* simulate missing A10 */
			if (j < 2) memcpy(&new_rom_table[7 - j][0], &new_rom_table[b][0], 4096);
		}
		nb = 8;
	} else if (l == 3072 || l == 6144 || l == 12288) {
		// 3 KB pages selected by P10/P11 (KTAA, homebrew such as mod_31_g7400):
		// recognised by size, as O2EM-NG does (3k-1/2/4-bank)
	//	SET_LED_ON;
         new_bank_type=4;
		 nb=l/3072;
		 for (int i = nb - 1; i >= 0; i--) {
        	if (f_read(&fil,&new_rom_table[i][1024], 3072, &br)!= FR_OK) {
				error(7);
			}
	    }
	} else if ((l == 2048 + 8192) || (l == 2048 + 16384)) {
		// C7010 chess (10 KB) or C7420 basic (18 KB): 2K cart ROM followed by the Z80 ROM
		new_bank_type = (l == 2048 + 8192) ? 5 : 6;
		if (f_read(&fil, &new_rom_table[0][1024], 2048, &br) != FR_OK) {
			error(7);
		}
		memcpy(&new_rom_table[0][3072], &new_rom_table[0][2048], 1024); /* simulate missing A10 */
		if (f_read(&fil, Z80_ROM, l - 2048, &br) != FR_OK) {
			error(7);
		}
		nb = 1;
	} else {
		new_bank_type=0;
		if (nb==4) new_bank_type=1;
		if (nb>4) new_bank_type=3;

		for (int i = nb - 1; i >= 0; i--) {
        	if (f_read(&fil,&new_rom_table[i][1024], 2048, &br)!= FR_OK) {
				error(7);
			}
	    	memcpy(&new_rom_table[i][3072], &new_rom_table[i][2048], 1024); /* simulate missing A10 */
    	}
	}
	    // mirror ROM in higher banks
    if (nb<2) memcpy(&new_rom_table[1],&new_rom_table[0],4096);
   	if (nb<4) memcpy(&new_rom_table[2],&new_rom_table[0],8192);
	
	
closefile:
	f_close(&fil);
	    
cleanup:
	f_mount(0, "", 1);

	return br;
}

void convert_ascii_file_to_VP(char* dest, char* source){
  dest[0]=ASCII_to_VP(' ');
  for (int i=1; i<16; i++){
    if (i-1 < strlen(source))
      dest[i]=ASCII_to_VP(source[i-1]);
    else
      dest[i] = ASCII_to_VP(' ');
  }
}

////////////////////////////////////////////////////////////////////////////////////
//                     PicoPAC 2 menu
////////////////////////////////////////////////////////////////////////////////////
// The menu ROM (menu_rom.h, 4 KB: bank 0 = splash, bank 1 = menu) is embedded in the
// firmware. File names are not patched into the ROM any more: the menu asks for a page
// and the PicoPAC rewrites the window page 0B00h-0BFFh of the menu bank:
//   0B18h ready token, 0B19h entries, 0B1Ah folder mask, 0B1Bh listing version,
//   0B1Ch page, 0B80h-0BFFh 8 rows x 16 characters (VP code * 4).
// Menu requests (extram writes): FDh = page then FCh = token; FEh = entry (1-based) +
// FFh = AAh = entry selected.

#define MENU_WIN        (&rom_table[0][0x0b00])
#define MENU_W_READY    0x18
#define MENU_W_NFILES   0x19
#define MENU_W_DIRMASK  0x1a
#define MENU_W_LISTVER  0x1b
#define MENU_W_PAGE     0x1c
#define MENU_MAX_ENTRIES 255

static uint8_t menu_listver = 0;

static void menu_load(void) {
	memset(rom_table, 0, sizeof(rom_table));
	// same layout load_file() gives a 4 KB image: file bank 1 (menu) is selected by P10=1
	memcpy(&rom_table[1][1024], &menu_rom[0], 2048);
	memcpy(&rom_table[0][1024], &menu_rom[2048], 2048);
	for (int i = 0; i < 2; i++)
		memcpy(&rom_table[i][3072], &rom_table[i][2048], 1024);   /* simulate missing A10 */
	memcpy(&rom_table[2], &rom_table[0], 8192);
}

// read curPath, folders first, ".." on top when not in the root
static void menu_list(void) {
	DIR_ENTRY *e = (DIR_ENTRY *)&files[0];
	if (!read_directory(curPath[0] ? curPath : "/"))
		num_dir_entries = 0;
	if (curPath[0]) {
		if (num_dir_entries >= MENU_MAX_ENTRIES) num_dir_entries = MENU_MAX_ENTRIES - 1;
		memmove(&e[1], &e[0], num_dir_entries * sizeof(DIR_ENTRY));
		memset(&e[0], 0, sizeof(DIR_ENTRY));
		e[0].isDir = 1;
		strcpy(e[0].long_filename, "..");
		num_dir_entries++;
	}
	if (num_dir_entries > MENU_MAX_ENTRIES) num_dir_entries = MENU_MAX_ENTRIES;
}

static void menu_fill_window(int page) {
	DIR_ENTRY *e = (DIR_ENTRY *)&files[0];
	uint8_t *w = MENU_WIN;
	uint8_t dirmask = 0;
	for (int r = 0; r < 8; r++) {
		int i = page * 8 + r;
		char name[40] = "";
		if (i < num_dir_entries) {
			strncpy(name, e[i].long_filename, 31);
			name[31] = 0;
			if (e[i].isDir) {
				dirmask |= 1 << r;
				if (strcmp(name, "..")) strcat(name, "/");
			} else {
				char *dot = strrchr(name, '.');      // hide .bin / .rom
				if (dot && dot != name) *dot = 0;
			}
		}
		uint8_t *row = &w[0x80 + r * 16];
		row[0] = ASCII_to_VP(' ') * 4;               // column 0: arrow, set by the menu
		for (int c = 1; c < 16; c++) {
			int k = c - 1;
			char ch = (k < (int)strlen(name)) ? name[k] : ' ';
			row[c] = ASCII_to_VP(ch) * 4;
		}
	}
	w[MENU_W_NFILES]  = num_dir_entries;
	w[MENU_W_DIRMASK] = dirmask;
	w[MENU_W_LISTVER] = menu_listver;
	w[MENU_W_PAGE]    = page;
}

// entry idx (0-based) is a folder: enter it or go back
static void menu_enter(int idx) {
	DIR_ENTRY *e = (DIR_ENTRY *)&files[0];
	if (strcmp(e[idx].long_filename, "..") == 0) {
		char *sl = strrchr(curPath, '/');
		if (sl) *sl = 0; else curPath[0] = 0;
	} else if (strlen(curPath) + strlen(e[idx].long_filename) + 2 < sizeof(curPath)) {
		strcat(curPath, "/");
		strcat(curPath, e[idx].long_filename);
	}
	menu_list();
	menu_listver++;
	menu_fill_window(0);
}

////////////////////////////////////////////////////////////////////////////////////
//                     PicoPAC Cart Main
////////////////////////////////////////////////////////////////////////////////////

void picopac_cart_main()
{
    uint32_t pins;
    uint32_t addr;
    uint32_t dataOut=0;
    uint16_t dataWrite=0;
	 int ret=0;

    int l, nb;
   

    gpio_init_mask(ALL_GPIO_MASK);
  
    
    stdio_init_all();   // for serial output, via printf()
    printf("Start\n");

 
  memset(extram,0,sizeof(extram));
  curPath[0]=0;
#if AUTOSTART_GAME
  {
	// same layout as load_newfile() for a standard 2/4/8 KB cart, straight into rom_table
	int nbk = sizeof(autostart_rom) / 2048;
	memset(rom_table, 0, sizeof(rom_table));
	for (int i = 0; i < nbk; i++) {
		int b = nbk - 1 - i;                     // file bank i -> rom_table[nbk-1-i]
		memcpy(&rom_table[b][1024], &autostart_rom[i * 2048], 2048);
		memcpy(&rom_table[b][3072], &rom_table[b][2048], 1024); /* simulate missing A10 */
	}
	if (nbk < 2) memcpy(&rom_table[1], &rom_table[0], 4096);
	if (nbk < 4) memcpy(&rom_table[2], &rom_table[0], 8192);
	new_bank_type = (nbk == 4) ? 1 : 0;
	voice_on = voice_load((uint8_t *)files);     // The Voice too, if its ROMs are on the flash
	newgame = 1;                                 // core1 goes straight to the game loop
	multicore_launch_core1(core1_main);
	set_sys_clock_khz(270000, true);             // same clock as the normal menu path
	if (voice_on) voice_run();
	while (1) tight_loop_contents();
  }
#endif
  menu_load();                      // the console can boot the menu right away
  multicore_launch_core1(core1_main);
  sleep_ms(400);
  menu_list();
  menu_fill_window(0);

 
  	// overclocking isn't necessary for most functions - but XEGS carts weren't working without it
	// I guess we might as well have it on all the time.
    
	set_sys_clock_khz(270000, true);
    //set_sys_clock_khz(170000, true);

  uint8_t last_token = 0;
  while (1) {
	 cmd_executing=false;

	uint8_t tok = extram[0xfc];
	if (tok != last_token) {                       // page request
		last_token = tok;
		menu_fill_window(extram[0xfd]);
		MENU_WIN[MENU_W_READY] = tok;
	}

    if ((gamechoosen>=1)) {
		int idx = gamechoosen - 1;
		// core1 keeps setting gamechoosen for as long as FFh reads AAh, i.e. for the whole
		// /WR pulse and until the menu writes FFh = 00h a few us later: wait for that,
		// otherwise the same number is taken again from the NEW listing (".." then
		// started the first game of the parent folder)
		absolute_time_t t_end = make_timeout_time_ms(20);
		while ((uint8_t)extram[0xff] == 0xaa && !time_reached(t_end))
			tight_loop_contents();
		extram[0xff] = 0;
		gamechoosen = 0;
		DIR_ENTRY *e = (DIR_ENTRY *)&files[0];
		if (idx >= num_dir_entries) continue;
		if (e[idx].isDir) {                        // folder: new listing, the menu reloads
			menu_enter(idx);
			continue;
		}
		static char path[300];
		snprintf(path, sizeof(path), "%s/%s", curPath, e[idx].long_filename);
		MENU_WIN[0x1d] = 0xb0;                     // w_boot: the menu parks the CPU

	load_newfile(path);
	// The Voice: standard 2/4/8 KB carts, if the speech ROMs are on the flash drive
	// (/voice or /O2Voice). files[] (the menu listing) is free from now on.
	if (new_bank_type == 0 || new_bank_type == 1)
		voice_on = voice_load((uint8_t *)files);
	// The CPU is parked in the menu's "jmp 07ECh". core1 now plays that loop itself, so
	// the game ROM can be put in place first; then the loop becomes JMP 000h (BIOS reset)
	// and the BIOS starts the game from 0400h exactly as after a RESET.
	boot_req = 1;
	absolute_time_t t_boot = make_timeout_time_ms(500);
	while (!boot_parked && !time_reached(t_boot))
		tight_loop_contents();
	memcpy(rom_table,new_rom_table,1024*32);
	if (boot_parked) {
		boot_go = 1;
		t_boot = make_timeout_time_ms(500);
		while (!boot_jumped && !time_reached(t_boot))
			tight_loop_contents();
	}

	newgame=1;
	break;      // game launched: load it only once (was reloaded every 1.4 s)
   }
  }

  // C7010 / C7420: core0 becomes the module's Z80
  if (new_bank_type == 5 || new_bank_type == 6)
	module_run();

  if (voice_on)
	voice_run();                  // core0: SP0256, PWM audio on GP28, T0

  while (1) tight_loop_contents();
}

 	
