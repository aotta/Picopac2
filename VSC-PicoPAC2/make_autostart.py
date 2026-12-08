#!/usr/bin/env python3
"""python make_autostart.py game.bin  ->  autostart_rom.h (game started at power-on
when AUTOSTART_GAME is 1 in picopac_cart.c). Standard 2/4/8 KB images only."""
import sys, zlib, os
d = open(sys.argv[1], 'rb').read()
assert len(d) in (2048, 4096, 8192), 'only 2, 4 or 8 KB standard cartridges'
out = ['// Game started at power-on when AUTOSTART_GAME is 1 (picopac_cart.c).',
       f'// Generated from {os.path.basename(sys.argv[1])} ({len(d)} bytes, CRC32 {zlib.crc32(d):08X}).',
       '#pragma once',
       f'static const unsigned char autostart_rom[{len(d)}] = {{']
for i in range(0, len(d), 16):
    out.append('  ' + ', '.join(f'0x{b:02X}' for b in d[i:i + 16]) + ',')
out.append('};')
open(os.path.join(os.path.dirname(os.path.abspath(__file__)), 'autostart_rom.h'), 'w').write('\n'.join(out) + '\n')
print('autostart_rom.h written')
