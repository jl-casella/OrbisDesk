#!/usr/bin/env python3
# SPDX-License-Identifier: Zlib
"""Actual trace header: disabled scopes neither read clocks nor emit reports."""
import subprocess,tempfile,shutil
from pathlib import Path
ROOT=Path(__file__).resolve().parents[1]
SOURCE=r'''
#include <cassert>
#include <cstdlib>
#include <ctime>
static unsigned clocks,logs;
#include "src/dxvk/pw_cs_dxvk_trace.h"
extern "C" std::chrono::steady_clock::time_point __real__ZNSt6chrono3_V212steady_clock3nowEv();
extern "C" std::chrono::steady_clock::time_point __wrap__ZNSt6chrono3_V212steady_clock3nowEv(){clocks++;return __real__ZNSt6chrono3_V212steady_clock3nowEv();}
int main(int argc,char**){
 bool on=argc==2;setenv("PW_CS_TRACE",on?"1":"0",1);assert(dxvk::pwCsTrace()==on);
 for(unsigned i=0;i<1000;i++){dxvk::PwCsScope scope(5);}dxvk::pwCsFormat(true);
 assert(clocks==(on?2000u:0u));assert(logs==(on?1u:0u));
 if(on){assert(dxvk::pwCsTimes().count[5]==1000);dxvk::pwCsTimes().report();assert(logs==17);}
}
'''
with tempfile.TemporaryDirectory() as directory:
    p=Path(directory);header=p/'src/dxvk/pw_cs_dxvk_trace.h';header.parent.mkdir(parents=True);shutil.copyfile(ROOT/'platform/ps4/pw_cs_dxvk_trace.h',header)
    env=p/'src/util/util_env.h';env.parent.mkdir();env.write_text('#pragma once\n#include <string>\nnamespace dxvk {namespace env {inline std::string getEnvVar(const char *name){const char *v=getenv(name);return v?v:"";}}}\n')
    log=p/'src/util/log/log.h';log.parent.mkdir();log.write_text('#pragma once\nnamespace dxvk {namespace str {template<class... T> int format(T...){return 0;}}struct Logger {static void info(int){logs++;}};}\n')
    (p/'test.cpp').write_text(SOURCE)
    subprocess.run(['c++','-std=c++17','-O2','-g','-Wall','-Wextra','-Werror','-fsanitize=address,undefined','-fno-omit-frame-pointer','-Wl,--wrap=_ZNSt6chrono3_V212steady_clock3nowEv','-I'+str(p),str(p/'test.cpp'),'-o',str(p/'check')],check=True)
    for args in ([],['on']):subprocess.run([str(p/'check'),*args],check=True)
print('PASS: actual DXVK trace scopes off/on, zero disabled clock reads/logs, accumulated scoped timings and bounded reports')
