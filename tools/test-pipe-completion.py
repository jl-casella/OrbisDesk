#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Overlapped pipe reads across processes (tests/pipe_completion_test.c), the GTA IV Social Club error 17 case.
Builds the test 32-bit (the game's side, it writes) and 64-bit (the launcher's side, it reads in a separate
process), lays them out as the console needs them, and runs them under the host Wine (.deps/wine/runtime/build/wine,
or --wine) in a private prefix. The host run only checks the test itself; the bug it guards against is the console
server's (a system APC dropped when SIGUSR1 cannot reach a separate process's thread; OrbisDesk 07.49,
tools/build-wine-delete-server.py), so the real check is on the console:

  python3 tools/test-pipe-completion.py --stage DIR --no-run
  copy DIR's contents to /data/orbisdesk/pipetest/ (FTP), then on the OrbisDesk desktop open
  Z:\\orbisdesk\\pipetest\\pipe_completion_test.exe; it takes about a minute and ends with a PASSED or FAILED box.
  pipe_completion_test.log there ends in "VERDICT: PASS". A build without the fix logs "event set while the read
  ... was pending" within the first few thousand messages of a "separate" round and ends in "VERDICT: FAIL".

Never touches the console or a shared build folder."""
import argparse,os,pathlib,shutil,subprocess,sys,tempfile
ROOT=pathlib.Path(__file__).resolve().parents[1]
CC='i686-w64-mingw32-gcc'
CC64='x86_64-w64-mingw32-gcc'
FLAGS=['-O2','-Wall','-Wextra','-Werror']
SOURCE=ROOT/'tests/pipe_completion_test.c'

def build(out):
    """The console layout: the 32-bit writer, and in sep\\ the 64-bit reader beside a libcef.dll, which makes
    OrbisDesk run it as a separate process (kernelbase ps4_cef_separate)."""
    (out/'sep').mkdir(parents=True,exist_ok=True)
    subprocess.run([CC,*FLAGS,str(SOURCE),'-o',str(out/'pipe_completion_test.exe')],check=True)
    subprocess.run([CC64,*FLAGS,str(SOURCE),'-o',str(out/'sep/pipe_completion_test64.exe')],check=True)
    (out/'sep/libcef.dll').write_text('Not a DLL: its presence makes OrbisDesk run pipe_completion_test64.exe '
                                      'as a separate process (tests/pipe_completion_test.c).\n')

def main():
    parser=argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument('--wine',default=str(ROOT/'.deps/wine/runtime/build/wine'))
    parser.add_argument('--stage',help='also copy the console layout to this folder')
    parser.add_argument('--no-run',action='store_true',help='only build (and stage); do not run under the host Wine')
    args=parser.parse_args()
    for cc in (CC,CC64):
        if not shutil.which(cc):sys.exit(cc+' is missing')
    if not args.no_run and not os.access(args.wine,os.X_OK):sys.exit('no host Wine at '+args.wine)
    work=pathlib.Path(tempfile.mkdtemp(prefix='pipe-completion-'))
    try:
        build(work/'test')
        print('built: pipe_completion_test.exe (32-bit), sep/pipe_completion_test64.exe (64-bit)')
        if args.stage:
            stage=pathlib.Path(args.stage)
            shutil.copytree(work/'test',stage,dirs_exist_ok=True)
            print('staged for the console in '+str(stage))
        if args.no_run:return
        env=dict(os.environ,WINEPREFIX=str(work/'prefix'),WINEDEBUG='-all')
        result=subprocess.run([args.wine,'pipe_completion_test.exe','nobox'],cwd=work/'test',env=env,
                              capture_output=True,text=True,timeout=900)
        lines=[l.strip() for l in result.stdout.splitlines() if l.strip()]
        log=work/'test/pipe_completion_test.log'
        ok=result.returncode==0 and lines and lines[-1]=='OK'
        print('pipe_completion_test: '+('OK' if ok else 'FAILED'))
        if not ok:
            print(log.read_text()[-4000:] if log.exists() else result.stdout[-4000:])
            print(result.stderr[-2000:])
            sys.exit(1)
    finally:
        shutil.rmtree(work,ignore_errors=True)

if __name__=='__main__':main()
