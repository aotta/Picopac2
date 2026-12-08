# PicoPAC2 – C7010 Chess and C7420 Home Computer module emulation

PicoPAC2 extends the [PicoPAC](https://github.com/aotta/PicoPAC) multicart for the
Philips Videopac / Magnavox Odyssey² with the emulation of the two "special"
cartridges that contained a second CPU:

| Module | Console | What is emulated |
|---|---|---|
| **C7010 Chess** | G7000 and G7400 | NSC800 (Z80) at 4.43 MHz, 8 KB ROM, 2 KB RAM, the two communication latches |
| **C7420 Home Computer (Microsoft BASIC)** | Videopac+ G7400 only | Z80 at 3.547 MHz, 16 KB ROM, 16 KB RAM (32 KB optional), latches, T0, INT, and a **virtual cassette recorder** |

No hardware change is needed: the original PicoPAC board (RP2040 "purple" Pico clone)
already has every signal the modules use (P10, P11, P14, /WR, pin E, T0).
Both modules have been tested on a real Videopac+ G7400.

## How it works

* **core1** keeps serving the cartridge bus from RAM, as in PicoPAC, and also handles
  the module latches, the Z80 RESET/INT lines and T0.
* **core0** runs a Z80 interpreter (`z80.c`) kept in sync with real time, so the
  handshakes with the Videopac happen with the original timing.
* RESET and INT pulses from the Videopac are only 10–12 µs long: core1 latches them so
  the Z80 never misses one.
* The latch written by the Videopac is updated at the end of /WR, like the 74LS374 of
  the real module (at the start of the pulse the 8048 bus does not carry valid data yet).

## ROM files

The ROMs are **not** included: use your own dumps. Each module is one file made of the
2 KB cartridge ROM followed by the Z80 ROM:

| File for the PicoPAC | Made of | Size |
|---|---|---|
| `C7010 Chess.bin` | `vp_C7010.bin` (2 KB) + `c7010_z80.bin` (8 KB) | 10240 bytes |
| `C7420 Basic.bin` | `vp_C7420.bin` (2 KB) + `c7420_z80.bin` (16 KB) | 18432 bytes |

On Windows:

```
copy /b vp_C7010.bin + c7010_z80.bin "C7010 Chess.bin"
copy /b vp_C7420.bin + c7420_z80.bin "C7420 Basic.bin"
```

Copy them to the PicoPAC disk like any other game: the firmware recognises the two
modules by their size.

## Using the modules

**Chess (C7010)** – after RESET press **1**, then **Y** to play white or **N** to play
black, then the level **1–6** (level 1 ≈ 30 moves per hour, level 2 ≈ 10 s per move).
Enter a move with four keys, e.g. `E 2 E 4`, and press **ENTER** (CLEAR deletes).

**BASIC (C7420, G7400 only)** – at SELECT GAME press **0** or **N**.
With the 32 KB option the BASIC still starts with 16 KB: type `CLEAR 50,-2` to use
all the memory (`PRINT FRE(0)` then shows about 30 KB).

### Virtual cassette

* `CSAVE "name"` saves the program to `/BASIC/name.bas` on the PicoPAC disk as a
  **text listing in the O2EM format**, so programs can be read and edited on the PC and
  exchanged with the emulator:

  ```
  ' address: 0x88C1 init: 00010 name: heli
  00010 REM *************
  00020 REM Hauptprogramm
  ...
  ```

  Names have at most 6 characters and upper/lower case matters, as on the original
  tape. A recording that is not a BASIC program is kept as raw tape bytes (`name.tap`).
* `CLOAD "name"` loads `/BASIC/name.bas` (text listings from O2EM work too) or a raw
  `.tap` file. `CLOAD` without a name, or with a name that does not exist, plays all
  the files of `/BASIC` one after the other, like a real tape: the BASIC shows
  `Found:` or `Skip:` for each program.
* Loading runs at the original speed (about 100 bytes per second plus a 3 second
  leader), like the real data recorder: while loading, the BASIC prints `Found:`
  through the Videopac, which answers in real time.
* With `TAPE_TURBO` (default) saving runs at full speed and takes a few seconds.
* Connect the PicoPAC to the PC by USB to copy the `.bas` files.

## Building

Build like PicoPAC with the Pico SDK (tested with SDK 1.5.1), **in Release**: the bus
loop timing does not work in a Debug build, so `CMakeLists.txt` forces Release.

Options in `picopac_cart.c`:

| Define | Default | Meaning |
|---|---|---|
| `C7420_RAM_32K` | 1 | 32 KB RAM expansion for the BASIC (0 = original 16 KB) |
| `TAPE_TURBO` | 1 | full speed Z80 during CSAVE (loading always runs at the original speed) |
| `MODULE_DIAG_LED` | 0 | the Pico LED blinks N times = last handshake step reached (debug) |
| `C7010_BUSLOG` | 0 | records the Videopac bus during a chess move into `/buslog.txt` (debug) |

## Other changes to PicoPAC

* A game is loaded only once (it was reloaded every 1.4 s while running).
* The 16 KB menu buffer is no longer on the 2 KB core0 stack.
* The menu lists only `.bin` and `.rom` files and skips folders.

## Credits and references

* PicoPAC by Andrea Ottaviani; parts derived from A8PicoCart by Robin Edwards.
* Module hardware description: MAME `bus/odyssey2/chess.cpp` and `homecomp.cpp`
  (BSD-3-Clause, hap), used as a reference; O2EM-NG for the C7010 behaviour.
* The chess engine of the C7010 is Gambiet by Wim Rens.
* Videopac technical documentation by Daniel Boris and Sören Gust.

## PicoPAC 2 menu

The menu ROM is now embedded in the firmware (`menu_rom.h`, built from
`../selectgame2` with `python build.py`), so `selectgame.bin` / `selectgame.$$$`
are no longer needed on the flash drive and are never rewritten.

- Splash screen: "PICOPAC 2" in striped block letters, credits below; fire skips it.
- Both joysticks drive the menu (up/down = line, left/right = page, fire = select,
  auto-repeat when held).
- Folders: shown first, in green, with a trailing `/`; `..` goes back. Up to 255
  entries per folder.
- The rows are synchronised to the beam position (VDC register A4), so the text no
  longer loses scanlines at the top/bottom of each row.

Menu/PicoPAC protocol: the menu writes the page to extram FDh and a token to FCh;
the PicoPAC fills the window page 0B00h-0BFFh of the menu bank (0B18h ready token,
0B19h entries, 0B1Ah folder mask, 0B1Bh listing version, 0B80h names) and copies the
token. Selection is unchanged: FEh = entry number, FFh = AAh.
