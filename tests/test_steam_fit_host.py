#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Run the install page's "probably won't run on a PS4" judgement (native/steam/steam_fit.cpp) against requirements
shaped as Steam's store, its Deck report and GOG's catalog give them."""
import pathlib, shutil, subprocess, tempfile
r=pathlib.Path(__file__).resolve().parents[1]
with tempfile.TemporaryDirectory(prefix='orbisdesk-fit-') as temp:
    work=pathlib.Path(temp)
    # the Playden copy the builders compile: upstream plus native/steam/patches, in order
    shutil.copytree(r/'upstream/playden-ps5/src',work/'playden/src')
    for patch in sorted((r/'native/steam/patches').glob('*.patch')):
        subprocess.run(['patch','--fuzz=0','-s','-p1','-i',str(patch)],cwd=work/'playden',check=True)
    subprocess.run(['clang++','-std=c++17','-DSTEAM_HOST','-g','-O1','-fsanitize=address,undefined','-fno-sanitize=vptr',
        '-mllvm','-asan-globals=0','-fno-omit-frame-pointer','-no-pie','-Wall','-Wextra','-Werror',
        '-I'+str(r/'native/steam'),'-I'+str(work/'playden/src'),
        str(r/'tests/steam_fit_host.cpp'),str(r/'native/steam/steam_fit.cpp'),
        str(work/'playden/src/steam/backend/json.cpp'),'-o',str(work/'test')],check=True)
    subprocess.run([str(work/'test')],check=True,timeout=120)
