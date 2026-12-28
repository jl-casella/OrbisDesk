#!/usr/bin/env python3
# SPDX-License-Identifier: LGPL-2.1-or-later
"""The separate process finds a program started by a path relative to its caller's folder: the real
dos_to_unix and job_image_to_unix of native/pop_wine_child.c. Mafia's Game.exe (Steam 40990) starts
".\\setup.exe"; without the folder the image was not read, its machine stayed 0, no WoW64 CPU was set,
and the child aborted with c0000135 (run-1039)."""
import os, pathlib, subprocess, tempfile

ROOT = pathlib.Path(__file__).resolve().parents[1]
source = (ROOT / 'native/pop_wine_child.c').read_text()


def part(start, end):
    assert source.count(start) == 1, start
    at = source.index(start)
    return source[at:source.index(end, at)]


real = (part('static int dos_to_unix(', '\n}\n') + '\n}\n' +
        part('static int job_image_to_unix(', '\n}\n') + '\n}\n')
assert 'job_image_to_unix(image, unix_image' in part('static void job_prepare(', '\n}\n')

code = r'''
#include <assert.h>
#include <stdio.h>
#include <string.h>
static char job_cwd[1024];
''' + real + r'''
static const char *map(const char *cwd, const char *image){
    static char out[1024];
    snprintf(job_cwd, sizeof(job_cwd), "%s", cwd);
    return job_image_to_unix(image, out, sizeof(out)) ? out : NULL;
}
int main(void){
    const char *mafia = "/data/orbisdesk/steam-games/40990/Mafia";
    /* run-1039: Game.exe asked for ".\\setup.exe" from its own folder */
    assert(!strcmp(map(mafia, ".\\setup.exe"), "/data/orbisdesk/steam-games/40990/Mafia/setup.exe"));
    assert(!strcmp(map(mafia, "setup.exe"), "/data/orbisdesk/steam-games/40990/Mafia/setup.exe"));
    assert(!strcmp(map(mafia, "bin\\tool.exe"), "/data/orbisdesk/steam-games/40990/Mafia/bin/tool.exe"));
    /* a drive path is as before, whatever the folder */
    assert(!strcmp(map(mafia, "Z:\\orbisdesk\\steam-games\\40990\\Mafia\\Game.exe"),
                   "/data/orbisdesk/steam-games/40990/Mafia/Game.exe"));
    assert(!strcmp(map("", "C:\\windows\\notepad.exe"), "/data/wine-prefix/drive_c/windows/notepad.exe"));
    /* no folder, a root-relative path or an unmapped drive: not guessed */
    assert(!map("", ".\\setup.exe"));
    assert(!map(mafia, "\\setup.exe"));
    assert(!map(mafia, "M:\\setup.exe"));
    assert(!map(mafia, ""));
    puts("relative image ok");
    return 0;
}
'''

with tempfile.TemporaryDirectory() as tmp:
    c = os.path.join(tmp, 't.c'); exe = os.path.join(tmp, 't')
    pathlib.Path(c).write_text(code)
    subprocess.run(['cc', '-std=gnu11', '-Wall', '-Werror', '-o', exe, c], check=True)
    print(subprocess.run([exe], check=True, capture_output=True, text=True).stdout.strip())
