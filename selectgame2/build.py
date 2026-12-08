#!/usr/bin/env python3
"""Builds the PicoPAC 2 menu: splash.asm (generated) + menu_main.asm -> pp2menu.bin (4 KB)
and ../VSC-PicoPAC2/menu_rom.h. Run from the selectgame2 folder: python build.py"""
import os, subprocess, sys

here = os.path.dirname(os.path.abspath(__file__))
os.chdir(here)
py = sys.executable


def run(*args):
    r = subprocess.run([py, *args])
    if r.returncode:
        sys.exit(r.returncode)


run('gen_splash.py', 'splash.asm')
run('tools/as48.py', 'splash.asm', 'splash.bin')
run('tools/as48.py', 'menu_main.asm', 'main.bin')
data = open('splash.bin', 'rb').read() + open('main.bin', 'rb').read()
assert len(data) == 4096
open('pp2menu.bin', 'wb').write(data)

hdr = os.path.join('..', 'VSC-PicoPAC2', 'menu_rom.h')
out = ['// PicoPAC 2 menu ROM - generated from selectgame2/pp2menu.bin (selectgame2/build.py)',
       '// bank 0 (0000-07FF) = splash, bank 1 (0800-0FFF) = menu',
       '#pragma once',
       'static const unsigned char menu_rom[4096] = {']
for i in range(0, 4096, 16):
    out.append('  ' + ', '.join(f'0x{b:02X}' for b in data[i:i + 16]) + ',')
out.append('};')
open(hdr, 'w').write('\n'.join(out) + '\n')
print('pp2menu.bin and', hdr, 'written')
