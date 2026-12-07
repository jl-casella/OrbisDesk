#!/usr/bin/env python3
"""Compile real Wine record builders plus PS4 topology using synthetic CPUID inputs."""
import argparse,json,os,pathlib,subprocess,tempfile
ROOT=pathlib.Path(__file__).resolve().parents[1]
p=argparse.ArgumentParser();p.add_argument('--wine-source',required=True,type=pathlib.Path);p.add_argument('--wine',required=True);a=p.parse_args()
work=pathlib.Path(tempfile.mkdtemp(prefix='orbis-topology-test-'))
source=(a.wine_source/'dlls/ntdll/unix/system.c').read_text()
helpers=source[source.index('static BOOL grow_logical_proc_buf(void)'):source.index('#ifdef linux\n\n/* Helper function for counting bitmap values')]
(work/'topology-under-test.h').write_text(helpers+(ROOT/'platform/ps4/pw_cpu_topology.inc.c').read_text())
env=dict(os.environ,WINEPREFIX=str(work/'prefix'),WINEDEBUG='-all')
results=[]
for bits,cc in [(32,'i686-w64-mingw32-gcc'),(64,'x86_64-w64-mingw32-gcc')]:
 exe=work/('test'+str(bits)+'.exe');subprocess.run([cc,'-O2','-Wall','-Wextra','-Werror','-I'+str(work),str(ROOT/'tests/cpu_topology_test.c'),'-o',str(exe)],check=True)
 r=subprocess.run([a.wine,str(exe)],env=env,capture_output=True,text=True,timeout=180);(work/('test'+str(bits)+'.log')).write_text(r.stdout+r.stderr);assert r.returncode==0,r.stdout+r.stderr
 results.append({'bits':bits,'output':r.stdout.strip()});print(bits,r.stdout.strip(),flush=True)
(work/'results.json').write_text(json.dumps({'scope':'host reference with synthetic CPUID, not PS4 acceptance','results':results},indent=2)+'\n');print(work)
