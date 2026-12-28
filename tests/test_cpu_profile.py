#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Check the compiled diagnostic gate and cumulative interval analysis."""
import importlib.util
from pathlib import Path
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]
spec = importlib.util.spec_from_file_location('cpu_profile', ROOT/'tools/analyse-cpu-profile.py')
profile = importlib.util.module_from_spec(spec)
spec.loader.exec_module(profile)


class ProfileTests(unittest.TestCase):
    def test_gate(self):
        source = r'''
#include <assert.h>
#include "hw_cpu_profile.h"
int main(void) {
 char tsc[64];
 assert(hw_cpu_profile_select("GTAIV.exe\r\n",11,"C:\\Games\\gtaiv.EXE",1,1600000000,tsc,sizeof(tsc)));
 assert(!strcmp(tsc,"--env=PW_QPC_TSC_HZ=1600000000"));
 const char *bad[]={"off","OFF\n","","../GTAIV.exe","GTAIV.exe\n\n","GTAIV.exe\nother.exe","GTAIV.exe\r","GTAIV.exe ",".exe","*.exe"};
 for(unsigned i=0;i<sizeof(bad)/sizeof(*bad);i++)
   assert(!hw_cpu_profile_select(bad[i],strlen(bad[i]),"GTAIV.exe",1,1,tsc,sizeof(tsc)));
 char large[128];memset(large,'a',sizeof(large));
 assert(!hw_cpu_profile_select(large,sizeof(large),"GTAIV.exe",1,1,tsc,sizeof(tsc)));
 assert(!hw_cpu_profile_select("GTAIV.exe\0x",11,"GTAIV.exe",1,1,tsc,sizeof(tsc)));
 assert(!hw_cpu_profile_select("GTAIV.exe",9,"C:\\Games\\other.exe",1,1,tsc,sizeof(tsc)));
 assert(!hw_cpu_profile_select("GTAIV.exe",9,"GTAIV.exe",0,1,tsc,sizeof(tsc)));
 assert(!hw_cpu_profile_select("GTAIV.exe",9,"GTAIV.exe",1,0,tsc,sizeof(tsc)));
 assert(!hw_cpu_profile_select("GTAIV.exe",9,"GTAIV.exe",1,1,tsc,4));
 assert(hw_cpu_profile_select("GTAIV.exe",9,"/games/GTAIV.exe",1,UINT64_MAX,tsc,sizeof(tsc)));
 return 0;
}
'''
        with tempfile.TemporaryDirectory() as directory:
            p = Path(directory)
            (p/'gate.c').write_text(source)
            subprocess.run(['cc', '-std=c11', '-Wall', '-Wextra', '-Werror', '-fsanitize=address,undefined',
                            '-I'+str(ROOT/'native'), str(p/'gate.c'), '-o', str(p/'gate')], check=True)
            subprocess.run([str(p/'gate')], check=True)

    def test_intervals(self):
        def cpu(t, user, kernel=0, native=7, available=True):
            if not available: return 'PWTHREADPERF wine_tid=00ab cpu_available=0\n'
            return (f'PWTHREADPERF wine_tid=00ab native_tid={native} wall_us={t} user_us={user} kernel_us={kernel} '
                    'io_in_blocks=0 io_out_blocks=0 voluntary=1 involuntary=2 minor_faults=3 major_faults=0\n')
        def elapsed(t, count):
            return (f'00ab: PW_NATIVE_PROFILE version=2 tid=00ab teb=1000 tsc={t} tsc_hz=1000 '
                    f'host_calls={count} guest_calls={count} unix_calls={count} syscall_calls={count} '
                    f'host_sysarch_ticks={count} guest_sysarch_ticks={count} '
                    f'unix_host_ticks={count} syscall_host_ticks={count} other_host_ticks={count}\n')
        with tempfile.TemporaryDirectory() as directory:
            p = Path(directory)/'run.log'
            p.write_text(cpu(1000000, 0)+elapsed(1000, 0)+cpu(3000000, 1000000, 500000)+elapsed(3000, 200))
            result = profile.analyse(p, 1, 3)
            self.assertEqual(result['threads'][0]['cpu_pct_one_core'], 75)
            self.assertEqual(result['native_elapsed_intervals'][0]['unix_calls_per_second'], 100)
            self.assertEqual(result['native_elapsed_intervals'][0]['elapsed_seconds']['unix_host_ticks'], .2)
            self.assertEqual(profile.analyse(p, 1.1, 3)['threads'], [])
            with p.open('a') as f:
                f.write(cpu(4000000, 0)+elapsed(4000, 0))  # reset
                f.write(cpu(5000000, 100000, native=8))  # reused Wine ID, new native ID
                f.write(cpu(6000000, 0, available=False))
                f.write(cpu(7000000, 300000, native=8))  # must be baseline after unavailable
                f.write('PWTHREADPERF wine_tid=bad native_tid=2\n')
            result = profile.analyse(p)
            self.assertEqual(len(result['cpu_intervals']), 1)
            self.assertEqual(len(result['native_elapsed_intervals']), 1)
            self.assertEqual(len(result['rejected_reports']), 4)
            with p.open('a') as f:
                f.write('PWCPUPROFILE enabled=1\n'+cpu(9000000, 400000, native=8))
            self.assertEqual(len(profile.analyse(p)['cpu_intervals']), 1)


if __name__ == '__main__':
    unittest.main()
