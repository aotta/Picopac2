# PicoPAC2

PicoPAC2 is the new firmware for [PicoPAC](https://github.com/aotta/PicoPAC), the
multicart for the Philips Videopac / Magnavox Odyssey² built on the cheap "purple"
RP2040 Pico clone. The hardware is the same as PicoPAC: no change to the board is
needed (the optional The Voice output uses two free pins, GP28/GP29).

![Splash screen and menu](pictures/menu.png)

| C7420 BASIC on a Videopac+ G7400 | C7010 Chess |
|---|---|
| ![BASIC](pictures/g7420_basic.jpeg) | ![Chess](pictures/g7010_chess.jpeg) |

**WARNING!** The "purple" Pico does not have the same pinout as the original green
Raspberry Pi Pico: you MUST use the clone or you may damage your hardware.

## What's new

* **C7010 Chess** and **C7420 Home Computer (Microsoft BASIC)** module emulation, with a
  virtual cassette recorder for `CSAVE` / `CLOAD`. Details in
  [VSC-PicoPAC2/README.md](VSC-PicoPAC2/README.md).
* **New menu**, embedded in the firmware: splash screen, both joysticks, folders,
  pages, no more `selectgame.bin` / `selectgame.$$$` on the flash drive.
* **Games start straight away** after the selection, without pressing RESET.
* **Automatic cartridge detection**, no special file names needed any more:
  * VP_31 and VP_40 (extROM) are recognised by their CRC;
  * 2, 4 and 8 KB standard cartridges;
  * 3, 6 and 12 KB images with 3 KB pages;
  * 12 KB Videopac+ games (e.g. 55+ and 58+) get the 16 KB "Rally" expansion, as in MAME.
* **The Voice** (SP0256 speech module) emulation, with PWM audio on GP28 (and the
  inverted signal on GP29 for a louder bridge output).
* Optional **auto-start build**: the firmware can start a chosen game at power-on,
  skipping the menu.

Tested on a Videopac+ G7400.

## Installation

1. Hold BOOTSEL, connect the Pico by USB and copy [`bin/PicoPAC2_cart.uf2`](bin/) to it.
2. Connect the PicoPAC by USB again: it shows up as a flash drive. Copy your games
   (`.bin` or `.rom`) to it, in folders if you like.
3. For the Chess and BASIC modules, prepare the ROM files as explained in
   [VSC-PicoPAC2/README.md](VSC-PicoPAC2/README.md#rom-files).
4. For The Voice, create a folder called `voice` in the root of the PicoPAC drive and
   copy the speech ROMs into it (see [The Voice](#the-voice) below).

No ROM is included in this repository: use your own dumps.

## The Voice

### Where to put the ROMs

The speech ROMs are not included. They are the same files used by MAME for The Voice
(`o2voice`): `sp0256b-019.bin` comes from the SP0256 chip, the two `spr128` files from
the speech ROMs of the module.

1. Connect the PicoPAC to the PC by USB: it shows up as a flash drive.
2. In the **root** of the drive create a folder called `voice` (`O2Voice` works too).
3. Copy the ROM files into it, **with exactly these names**:

| File | Size | Content | Needed |
|---|---|---|---|
| `sp0256b-019.bin` | 2048 bytes | internal ROM of the SP0256B-019 | yes |
| `spr128-003.bin` | 16384 bytes | speech ROM of The Voice | yes |
| `spr128-004.bin` | 16384 bytes | speech ROM of the Sid the Spellbinder cartridge | only for Sid the Spellbinder |

The drive then looks like this:

```
PicoPAC drive
├── voice
│   ├── sp0256b-019.bin
│   ├── spr128-003.bin
│   └── spr128-004.bin
├── BASIC
├── 01 Speedway.bin
├── ...
```

4. Eject the drive and restart the console.

The firmware reads the ROMs every time a game is started. If the first two files are
found with the right size, The Voice is enabled for standard 2/4/8 KB games; if they
are missing, the games simply run without speech. Games written for The Voice include
Nimble Numbers Ned, Type & Tell, Smithereens, Sid the Spellbinder, Killer Bees and
Turtles.

### Audio output

Audio is a PWM signal on **GP28**; GP29 carries the same signal inverted.

* **Passive buzzer** (recommended): a small 12 mm *passive* magnetic buzzer between
  GP28 and GND. Users report it is much louder and clearer than a piezo disc, and it
  fits in the cartridge shell (a 12 mm hole in the front lets the sound out).
* **Piezo disc** between GP28 and GND: works, but the volume is very low. Connecting
  it between GP28 and GP29 (bridge output) makes it a little louder.
* **Amplified speaker**: GP28 through an RC low-pass filter (e.g. 1 kΩ + 10 nF) to the
  input of a small amplifier or powered speaker. This is the loudest option.

An *active* buzzer (the kind that beeps on its own when connected to a battery) has
its own oscillator and is not recommended: it is made to play a single tone, not
speech.

## Auto-start build

In `VSC-PicoPAC2/picopac_cart.c` set `#define AUTOSTART_GAME 1` and create the game
header with

```
cd VSC-PicoPAC2
python make_autostart.py mygame.bin
```

The firmware then starts `mygame.bin` at power-on without showing the menu
(standard 2, 4 or 8 KB cartridges only). With `AUTOSTART_GAME 0` (default) you get
the normal PicoPAC2 with the menu. `autostart_rom.h` is not part of the repository
because it contains a game ROM.

## Repository contents

| Folder | Content |
|---|---|
| `VSC-PicoPAC2` | firmware sources (Pico SDK 1.5.1, VS Code) |
| `selectgame2` | menu sources (8048 assembler); `python build.py` rebuilds `VSC-PicoPAC2/menu_rom.h` |
| `bin` | ready-to-flash firmware |
| `pictures` | screenshots and photos |

The PCB, Gerber files and 3D printed shell are those of
[PicoPAC](https://github.com/aotta/PicoPAC).

## Building

Build with the Pico SDK (tested with 1.5.1) **in Release**: the bus loop timing does
not work in a Debug build, so `CMakeLists.txt` forces Release. The build options are
listed in [VSC-PicoPAC2/README.md](VSC-PicoPAC2/README.md#building).

## Credits

* PicoPAC by Andrea Ottaviani, based on the Videopac micro SD cart by Wilco2009; parts
  derived from A8PicoCart by Robin Edwards.
* SP0256 core: C port of the MAME sp0256 device (Joseph Zbiciak, Tim Lindner,
  BSD-3-Clause); The Voice wiring from MAME's o2_voice device (Wilbert Pol, Fabio
  Priuli).
* Module hardware description: MAME `chess.cpp` and `homecomp.cpp` (hap); O2EM-NG.
* The chess engine of the C7010 is Gambiet by Wim Rens.
* Videopac technical documentation by Daniel Boris and Sören Gust.

## License

GPL-3.0, like PicoPAC (see [LICENSE](LICENSE)). The MAME-derived parts keep their
BSD-3-Clause notices.
