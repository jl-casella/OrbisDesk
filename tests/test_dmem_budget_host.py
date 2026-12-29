#!/usr/bin/env python3
"""Host check of native/hw_dmem_budget.h: the sysctl written, no user change, and the consoles left alone."""
import pathlib
import shutil
import subprocess
import tempfile

ROOT = pathlib.Path(__file__).resolve().parents[1]
CODE = r'''
#include <assert.h>
#include <errno.h>
#include <stdio.h>
#include <string.h>
#include "hw_dmem_budget.h"
static int writes,fail_at,error_value;
static uint64_t written;
static int fake_sysctl(const int *name,unsigned int count,void *old,size_t *old_size,const void *new_,size_t new_size)
{
    if(count==2&&name[0]==0&&name[1]==3) {
        assert(new_size==strlen("kern.dmem.game_budget_limit")&&!memcmp(new_,"kern.dmem.game_budget_limit",new_size));
        if(fail_at==1) {error_value=ENOENT;return -1;}
        ((int*)old)[0]=1;((int*)old)[1]=45;((int*)old)[2]=366;*old_size=3*sizeof(int);return 0;
    }
    assert(count==3&&name[2]==366&&!old&&!old_size&&new_size==8);
    if(fail_at==2) {error_value=EPERM;return -1;}
    memcpy(&written,new_,8);writes++;return 0;
}
static int fake_error(void) {return error_value;}
static const struct hw_dmem_ops ops={fake_sysctl,fake_error};
static int run(int model,uint64_t dmem,char *line)
{
    writes=0;written=0;
    return hw_dmem_budget_raise(&ops,model,dmem,line,128);
}
int main(void)
{
    char line[128];
    assert(run(0,4608ULL<<20,line)&&writes==1&&written==(5376ULL<<20)&&strstr(line,"raised limit_mb=5376"));
    assert(!run(1,4608ULL<<20,line)&&!writes&&strstr(line,"skipped"));   /* PS4 Pro */
    assert(!run(0,5120ULL<<20,line)&&!writes&&strstr(line,"skipped"));   /* another size */
    fail_at=1;assert(!run(0,4608ULL<<20,line)&&!writes&&strstr(line,"step=name"));
    fail_at=2;assert(!run(0,4608ULL<<20,line)&&!writes&&strstr(line,"step=write"));
    puts("PASS: native/hw_dmem_budget.h");
    return 0;
}
'''
compiler = shutil.which('clang') or shutil.which('cc')
with tempfile.TemporaryDirectory() as temporary:
    out = pathlib.Path(temporary)
    (out / 't.c').write_text(CODE)
    subprocess.run([compiler, '-std=c11', '-Wall', '-Wextra', '-Werror', '-D_GNU_SOURCE', '-I', str(ROOT / 'native'),
                    str(out / 't.c'), '-o', str(out / 't')], check=True)
    subprocess.run([str(out / 't')], check=True)

hardware = (ROOT / 'native/wine_hardware.c').read_text()
jailbreak = hardware[hardware.index('static void pw_hw_jailbreak(void)\n{'):]
# at uid 0 only: after the jailbreak, before the title goes back to the app's user
assert jailbreak.index('if(!jailbroken) return;') < jailbreak.index('raise_dmem_budget();') < jailbreak.index('setuid((uid_t)own)')
assert 'seteuid' not in hardware and 'pw_hw_dmem_budget' not in hardware
print('PASS: raised once, at the jailbreak, without changing the user')
