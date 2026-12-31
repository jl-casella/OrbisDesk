#!/usr/bin/env python3
# SPDX-License-Identifier: LGPL-2.1-or-later
"""The guest DLL clash check compares the program's folder with repeated backslashes collapsed: the real
loop of tools/build-guest-hw.py. Assassin's Creed's launcher (Steam 15100) starts
"...\\15100\\\\AssassinsCreed_Dx10.exe" (run-1041) or ".\\AssassinsCreed_Dx10.exe" (run-1044, resolved by
GetFullPathNameW against the game folder); the doubled backslash made the folder differ from the one the
launcher loaded Steam.dll from, and the game was refused as if another Steam.dll were loaded (run-1041)."""
import os, pathlib, subprocess, tempfile

ROOT = pathlib.Path(__file__).resolve().parents[1]
source = (ROOT / 'tools/build-guest-hw.py').read_text()
start = '        for (from = start; *from && image_len < MAX_PATH - 1; from++)'
end = '        dir_len = slash ? slash - image + 1 : 0;\n'
assert source.count(start) == 1 and source.count(end) == 1
loop = source[source.index(start):source.index(end) + len(end)]
assert '\\' not in loop, 'the loop is copied as C text; it must not depend on Python escapes'
block = source[source.index(start) - 2000:source.index('if (box) box( NULL, text, slash ? slash + 1 : app_name')]
for use in ('memcpy( dir, image, dir_len', '!wcsnicmp( image, windows, windows_len', 'image[windows_len] == 0x5c',
            'DWORD full_len = GetFullPathNameW( app_name, MAX_PATH, full, NULL );',
            '*start = full_len && full_len < MAX_PATH ? full : app_name;'):
    assert use in block, use

code = r'''
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include <wchar.h>
#define MAX_PATH 260
typedef wchar_t WCHAR; typedef unsigned UINT;
/* full: what GetFullPathNameW gave (the console resolves a relative path against the current folder, the
 * game's); the host test passes it in */
static UINT dir_of(const WCHAR *start, WCHAR *out){
    static WCHAR image[MAX_PATH];
    UINT image_len = 0, dir_len;
    const WCHAR *slash, *from;
''' + loop + r'''
    memcpy(out, image, dir_len * sizeof(WCHAR)); out[dir_len] = 0;
    return dir_len;
}
int main(void){
    WCHAR dir[MAX_PATH];
    const WCHAR *game = L"Z:\\orbisdesk\\steam-games\\15100\\";
    /* run-1041: the launcher's Steam.dll is Z:\orbisdesk\steam-games\15100\Steam.dll */
    assert(dir_of(L"Z:\\orbisdesk\\steam-games\\15100\\\\AssassinsCreed_Dx10.exe", dir) == wcslen(game));
    assert(!wcscmp(dir, game));
    assert(dir_of(L"Z:\\orbisdesk\\steam-games\\15100\\AssassinsCreed_Dx10.exe", dir) == wcslen(game));
    assert(!wcscmp(dir, game));
    assert(dir_of(L"Z:\\a\\\\\\b\\\\c.exe", dir) && !wcscmp(dir, L"Z:\\a\\b\\"));
    /* a UNC or \\?\ prefix keeps its two leading backslashes */
    assert(dir_of(L"\\\\server\\share\\x.exe", dir) && !wcscmp(dir, L"\\\\server\\share\\"));
    assert(dir_of(L"\\\\?\\C:\\x.exe", dir) && !wcscmp(dir, L"\\\\?\\C:\\"));
    /* no folder: nothing to compare */
    assert(dir_of(L"x.exe", dir) == 0);
    puts("clash path ok");
    return 0;
}
'''

with tempfile.TemporaryDirectory() as tmp:
    c = os.path.join(tmp, 't.c'); exe = os.path.join(tmp, 't')
    pathlib.Path(c).write_text(code)
    subprocess.run(['cc', '-std=gnu11', '-Wall', '-Werror', '-fsanitize=address,undefined', '-o', exe, c], check=True)
    print(subprocess.run([exe], check=True, capture_output=True, text=True).stdout.strip())
