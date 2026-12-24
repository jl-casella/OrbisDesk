#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Real Steam UI and USB poll/map functions with simulated reports; no physical ABI acceptance."""
from pathlib import Path
import os
import subprocess
import tempfile

root = Path(__file__).resolve().parents[1]
parent = os.environ.get('STEAM_KEYBOARD_TEST_DIR') or os.environ.get('RUNNER_TEMP')
if parent:
    Path(parent).mkdir(parents=True, exist_ok=True)
with tempfile.TemporaryDirectory(prefix='orbisdesk-keyboard-', dir=parent) as temporary:
    build = Path(temporary)
    (build / 'qrcodegen.h').write_text(r'''#include <stdbool.h>
#include <stdint.h>
enum qrcodegen_Ecc { qrcodegen_Ecc_MEDIUM };
enum { qrcodegen_BUFFER_LEN_MAX = 1024, qrcodegen_VERSION_MIN = 1, qrcodegen_VERSION_MAX = 40,
       qrcodegen_Mask_AUTO = -1 };
bool qrcodegen_encodeText(const char *, uint8_t *, uint8_t *, enum qrcodegen_Ecc, int, int, int, bool);
int qrcodegen_getSize(const uint8_t *);
bool qrcodegen_getModule(const uint8_t *, int, int);
''')
    source = (root / 'native/hw_pad.c').read_text()

    def section(start, end):
        begin = source.index(start)
        return source[begin:source.index(end, begin)]

    routing = section('enum {VK_BACK=', 'static const struct {uint32_t button,type,code;} pad_map')
    routing += section('static const uint32_t modifier_vk[8]', 'static pthread_once_t once=')
    routing += section('static int poll_keyboard(', '/* Mouse and keyboard, opened')
    fixture = (root / 'tests/steam_keyboard_route_host.c').read_text()
    assert fixture.count('/* ACTUAL_KEYBOARD_ROUTING */') == 1
    (build / 'route.c').write_text(fixture.replace('/* ACTUAL_KEYBOARD_ROUTING */', routing))
    for name, test in [('ui', root / 'tests/steam_keyboard_host.c'), ('route', build / 'route.c')]:
        binary = build / name
        subprocess.run(['clang-19', '-std=gnu11', '-DSTEAM_HOST', '-O1', '-g',
                        '-fsanitize=address,undefined', '-fno-omit-frame-pointer',
                        '-ffunction-sections', '-fdata-sections', '-Wl,--gc-sections',
                        '-I'+str(build), '-I'+str(root / 'native/steam'), '-I'+str(root / 'platform/ps4'),
                        str(root / 'native/steam/steam_ui.c'), str(test), '-pthread', '-o', str(binary)], check=True)
        for trace in (['0', '1'] if name == 'route' else [None]):
            result = subprocess.run([str(binary)] + ([trace] if trace else []),
                                    check=True, timeout=10, capture_output=True, text=True)
            print(result.stdout, end='')
            if trace == '0':
                assert not result.stderr, result.stderr
            elif trace == '1':
                for marker in ('keyboard_state', 'keyboard_probe', 'keyboard_ui_probe'):
                    assert marker in result.stderr, marker
    print('PASS: keyboard diagnostics absent with traces off and present with traces on (ASan/UBSan)')
