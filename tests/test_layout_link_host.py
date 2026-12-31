#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""native/hw_layout_link.h: which started programs use their launcher's Steam layout, in C and C++."""
from pathlib import Path
import subprocess
import tempfile

root = Path(__file__).resolve().parents[1]
code = r"""#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "hw_layout_link.h"
static char from[HW_INSTALL_KEY_MAX];
static int written;
static int note(const char *program,const char *launcher){from[0]=0;return hw_layout_link_note(".",program,launcher,from,sizeof(from),&written);}
static void put(const char *name,const char *text){FILE *f=fopen(name,"w");assert(f);fputs(text,f);fclose(f);}
static const char *used(const char *key){static char out[HW_INSTALL_KEY_MAX];return hw_layout_from(".",key,out,sizeof(out))?out:"";}
int main(void){
 const char *launcher="E:\\PC\\Sands\\PrinceOfPersia.EXE";
 /* a launcher without an app or layout gives nothing */
 assert(!note("E:\\PC\\Sands\\POP.exe",launcher) && !*used("pop.exe"));
 put("princeofpersia.exe.app","13600 play\n");
 assert(note("E:\\PC\\Sands\\POP.exe",launcher) && written && !strcmp(from,"princeofpersia.exe") && !strcmp(used("POP.exe"),"princeofpersia.exe"));
 assert(note("e:/pc/sands/pop.exe",launcher) && !written);  /* known already: not written again */
 /* below the launcher's folder, as Unreal's; through a second launcher, the first one that has files */
 assert(note("E:\\PC\\Sands\\Game\\Binaries\\Win64\\Game-Shipping.exe",launcher));
 assert(note("E:\\PC\\Sands\\bin\\Real.exe","E:\\PC\\Sands\\POP.exe") && !strcmp(from,"princeofpersia.exe"));
 /* another folder, a folder that only begins alike, above it, the launcher itself, bare names */
 assert(!note("C:\\orbis\\steam-open.exe",launcher) && !note("E:\\PC\\Sands2\\Two.exe",launcher) && !note("E:\\PC\\Up.exe",launcher));
 assert(!note("E:\\PC\\Sands\\bin\\..\\PrinceOfPersia.exe",launcher) && !note("Bare.exe",launcher) && !note("E:\\PC\\Sands\\X.exe","PrinceOfPersia.EXE"));
 /* a launcher at a drive's root, or under Windows: its folder is no game's */
 put("root.exe.app","1 play\n");
 assert(!note("E:\\Any\\Any.exe","E:\\root.exe") && !note("E:\\Any.exe","E:\\root.exe"));
 assert(!note("C:\\windows\\system32\\notepad.exe","C:\\windows\\root.exe"));
 /* crash reporters, installers, redistributables and other helpers; names that only look like them are games */
 const char *helpers[]={"UnityCrashHandler64.exe","CrashReportClient.exe","crashpad_handler.exe","CrashSender1402.exe","unins000.exe","setup.exe",
  "_CommonRedist\\vcredist\\2010\\x86.exe","__Installer\\a.exe","Support\\EasyAntiCheat\\EAC.exe","GameConfig.exe","CefSharp.BrowserSubprocess.exe"};
 char path[256];
 for(unsigned i=0;i<sizeof(helpers)/sizeof(helpers[0]);i++){snprintf(path,sizeof(path),"E:\\PC\\Sands\\%s",helpers[i]);assert(!note(path,launcher));}
 assert(note("E:\\PC\\Sands\\CrashBandicoot.exe",launcher));
 /* only the part below the launcher's folder counts */
 put("play.exe.vdf","layout\n");
 assert(note("D:\\Setup Files\\Game\\g.exe","D:\\Setup Files\\Game\\Play.exe"));
 /* its own app or layout wins, and nothing is noted over it */
 put("own.exe.vdf","layout\n");assert(!note("E:\\PC\\Sands\\Own.exe",launcher));
 put("pop.exe.app","22330 user\n");assert(!*used("pop.exe"));assert(!remove("pop.exe.app") && *used("pop.exe"));
 /* cleared by the user: stays cleared */
 put("pop.exe.from","-\n");assert(!note("E:\\PC\\Sands\\POP.exe",launcher) && !*used("pop.exe"));
 /* a damaged file, or one naming a path, gives nothing */
 put("bad.exe.from","");assert(!*used("bad.exe"));put("bad.exe.from","..\\x\n");assert(!*used("bad.exe"));
 /* shared launchers: by install; DOSBox.exe's own files come before the game's launcher's; another install is untouched */
 const char *dos="Z:\\orbisdesk\\gog-games\\77\\DOSBOX\\DOSBox.exe";
 put("duke.exe.app","434050 play\n");
 assert(note(dos,"Z:\\orbisdesk\\gog-games\\77\\Duke.exe") && !strcmp(used("DOSBox.exe@gog-77"),"duke.exe"));
 assert(!*used("DOSBox.exe@gog-78") && !*used("DOSBox.exe"));
 put("dosbox.exe.app","5 user\n");assert(!*used("DOSBox.exe@gog-77"));
 /* DOSBox.exe's shared files are no install's own: they are never passed on */
 assert(!note("Z:\\orbisdesk\\gog-games\\78\\DOSBOX\\tool.exe","Z:\\orbisdesk\\gog-games\\78\\DOSBOX\\DOSBox.exe"));
 puts("ok");return 0;}
"""
for compiler, name, standard in (('gcc', 'check.c', '-std=gnu11'), ('g++', 'check.cpp', '-std=c++17')):
    with tempfile.TemporaryDirectory() as work:
        source = Path(work) / name
        source.write_text('#define HW_INSTALL_SHARED_FILE "launchers.txt"\n' + code)
        subprocess.run([compiler, standard, '-Wall', '-Wextra', '-Werror', '-Wno-format-truncation', '-Wno-unused-function',
                        '-fsanitize=address,undefined', f'-I{root / "native"}', str(source), '-o', f'{work}/check'], check=True)
        out = subprocess.run([f'{work}/check'], cwd=work, capture_output=True, text=True)
        assert out.returncode == 0 and out.stdout == 'ok\n', (compiler, out.stdout, out.stderr)
print('PASS: launcher layout link host test')
