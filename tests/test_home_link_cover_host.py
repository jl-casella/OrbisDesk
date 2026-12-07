#!/usr/bin/env python3
# SPDX-License-Identifier: LGPL-2.1-or-later
"""Host test of a tile's picture on OrbisDesk's start screen (native/home_link_cover.c, docs/HOME_TILES.md), from WSL:
    wsl -d Ubuntu-22.04 -- python3 tests/test_home_link_cover_host.py
The decoder is compiled with AddressSanitizer and UndefinedBehaviorSanitizer against the SDK's stb_image (found in
.deps here or in a checkout above), with HL_DIR in a temporary folder. A 512x512 PNG with four coloured quadrants
(the top-left one half transparent) must come back as 235x235 pixels with the same quadrants, blended over black; a
missing picture, a bad tile ID and a file that is not a PNG must each fail with their reason. Exits 77 without the
SDK."""
import pathlib, shutil, struct, subprocess, sys, tempfile, zlib

ROOT = pathlib.Path(__file__).resolve().parents[1]
RUN = ['setarch', 'x86_64', '-R'] if shutil.which('setarch') else []   # clang 14's ASan under WSL's large ASLR


def sdk_include():
    for base in (ROOT, *ROOT.parents):
        include = base / '.deps/sdk/OpenOrbis/PS4Toolchain/include'
        if (include / 'stb/stb_image.h').is_file():
            return include
    print('SKIP: no .deps/sdk/OpenOrbis/PS4Toolchain/include/stb/stb_image.h here or above ' + str(ROOT))
    sys.exit(77)


def png(width, height, pixel):
    """an 8-bit RGBA PNG; pixel(x, y) gives (r, g, b, a)"""
    rows = b''.join(b'\0' + b''.join(bytes(pixel(x, y)) for x in range(width)) for y in range(height))
    chunk = lambda kind, data: struct.pack('>I', len(data)) + kind + data + struct.pack('>I', zlib.crc32(kind + data))
    return (b'\x89PNG\r\n\x1a\n' + chunk(b'IHDR', struct.pack('>IIBBBBB', width, height, 8, 6, 0, 0, 0)) +
            chunk(b'IDAT', zlib.compress(rows)) + chunk(b'IEND', b''))


DRIVER = r'''
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
int pw_home_link_cover( const char *tile, uint32_t *out, int side, char *why, size_t why_size );
int main( int argc, char **argv )
{
    enum { SIDE = 235 };
    static uint32_t out[SIDE * SIDE];
    char why[128];
    int ok = pw_home_link_cover( argv[1], out, SIDE, why, sizeof(why) );
    (void)argc;
    if (!ok) { printf( "fail %s\n", why ); return 0; }
    printf( "ok %08x %08x %08x %08x %08x\n", out[10 * SIDE + 10], out[10 * SIDE + SIDE - 10], out[(SIDE - 10) * SIDE + 10],
            out[(SIDE - 10) * SIDE + SIDE - 10], out[(SIDE / 2) * SIDE + SIDE / 2] );
    return 0;
}
'''

include = sdk_include()
with tempfile.TemporaryDirectory() as t:
    t = pathlib.Path(t)
    tiles = t / 'home-links' / 'tiles'
    tiles.mkdir(parents=True)
    (t / 'driver.c').write_text(DRIVER)
    subprocess.run(['clang', '-g', '-O1', '-w', '-fsanitize=address,undefined', '-fno-sanitize-recover=all',
                    '-DHL_DIR="%s"' % (t / 'home-links'), '-I', str(ROOT / 'native'), '-isystem', str(include),
                    str(t / 'driver.c'), str(ROOT / 'native/home_link_cover.c'), '-o', str(t / 'driver')], check=True)
    run = lambda tile: subprocess.run([*RUN, str(t / 'driver'), tile], capture_output=True, text=True, check=True).stdout.split()

    def quadrant(x, y):
        if y < 256:
            return (255, 0, 0, 128) if x < 256 else (0, 255, 0, 255)
        return (0, 0, 255, 255) if x < 256 else (255, 255, 255, 255)
    (tiles / 'ORBL00005.png').write_bytes(png(512, 512, quadrant))
    got = run('ORBL00005')
    assert got[0] == 'ok', got
    top_left, top_right, bottom_left, bottom_right = (int(v, 16) for v in got[1:5])
    assert top_left == 0xff800000, hex(top_left)       # red, half transparent over black
    assert top_right == 0xff00ff00 and bottom_left == 0xff0000ff and bottom_right == 0xffffffff, got
    print('PASS: a 512x512 picture scaled to 235x235, over black')

    # Big Picture's picture: the art in the middle third over a blurred fill, its place in a tEXt chunk
    # (native/steam/steam_covers.cpp): the fill comes back black, the art as it is
    fill = lambda x, y: (40, 90, 160, 255) if x < 170 or x >= 342 else (250, 200, 10, 255)
    plain = png(512, 512, fill)
    text = b'OrbisDesk-art\0' + b'170,0,172,512'
    tagged = plain[:33] + struct.pack('>I', len(text)) + b'tEXt' + text + \
        struct.pack('>I', zlib.crc32(b'tEXt' + text)) + plain[33:]
    (tiles / 'ORBL00008.png').write_bytes(tagged)
    got = run('ORBL00008')
    assert got[0] == 'ok', got
    left, right, _, _, middle = (int(v, 16) for v in got[1:6])
    assert left == 0xff000000 and right == 0xff000000 and middle == 0xfffac80a, got
    (tiles / 'ORBL00009.png').write_bytes(plain)   # without the chunk: every pixel as it is
    assert int(run('ORBL00009')[1], 16) == 0xff285aa0, run('ORBL00009')
    print('PASS: the art rectangle of a Big Picture picture keeps the art and makes its sides black')

    assert run('ORBL00006') == ['fail', 'no', 'picture', 'kept'], run('ORBL00006')
    assert run('CUSA12345')[:3] == ['fail', 'bad', 'arguments']
    (tiles / 'ORBL00007.png').write_bytes(b'not a png at all')
    assert run('ORBL00007')[:4] == ['fail', 'not', 'a', 'PNG'], run('ORBL00007')
    print('PASS: no picture, a bad tile ID and a file that is not a PNG fail with their reason')
print('PASS')
