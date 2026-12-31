#!/usr/bin/env python3
"""Host check of platform/ps4/pw_wine_memory.c: the mini-app pool's free bytes, summed from the largest-free-run query."""
import pathlib
import shutil
import subprocess
import tempfile

ROOT = pathlib.Path(__file__).resolve().parents[1]
source = (ROOT / 'platform/ps4/pw_wine_memory.c').read_text()
start = source.index('/* free bytes of dmem0 in [start, end)')
helper = source[start:source.index('/* SceKernelDirectMemoryQueryInfo */')]
CODE = r"""
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#define MB (1ull<<20)
#define POOL (768*MB)
#define PW_MINIPOOL_SWITCH "switch"
#define PW_MINIPOOL_BYTES POOL
#define PW_MINIPOOL_USABLE (640*MB)
struct stat {int unused;};
static int switch_on=1,ioctls,pw_minipool_raised;
static uint64_t clock_us=1000000;
static int stat(const char *path,struct stat *st) {(void)path;(void)st;return switch_on?0:-1;}
static uint64_t sceKernelGetProcessTime(void) {return clock_us;}
static struct {unsigned long long at,size;} runs[1024];
static int count,empty; /* empty: the answer for a range with nothing free: 0, -errno, or 1 (a run outside the range) */
static long pw_mp_sys(long n,long fd,long request,long arg)
{
    unsigned long long *q=(unsigned long long *)arg,best=0,at=0;
    if(n==5) return 7;
    ioctls++;
    assert(n==54&&fd==7&&request==(long)0xc0208016ul);
    for(int i=0;i<count;i++) {
        unsigned long long s=runs[i].at>q[0]?runs[i].at:q[0],e=runs[i].at+runs[i].size<q[1]?runs[i].at+runs[i].size:q[1];
        if(e>s&&e-s>best) {best=e-s;at=s;}
    }
    if(!best) {
        if(empty<0) return empty;
        if(empty) {q[0]=q[1];q[3]=MB;} else q[3]=0;
        return 0;
    }
    q[0]=at;q[3]=best;return 0;
}
""" + helper + r"""
static long long sum(void) {unsigned queries=0;long none=0;return pw_minipool_free_in(7,0,POOL,&queries,&none);}
int main(int argc,char **argv)
{
    if(argc>1) {    /* the first counts with argv[1] MB free: main's caller reads the log */
        int mb=0;sscanf(argv[1],"%d",&mb);
        empty=-12;count=mb>0;runs[0].at=POOL-mb*MB;runs[0].size=mb*MB;if(mb<0) empty=-9;
        pw_minipool_walk();count=1;runs[0].at=0;runs[0].size=MB;pw_minipool_walk();
        return 0;
    }
    const int answers[]={0,-12,-35,-22,1};
    for(int i=0;i<5;i++) {
        empty=answers[i];
        count=1;runs[0].at=0;runs[0].size=POOL;assert(sum()==(long long)POOL);              /* all free */
        runs[0].at=194*MB;runs[0].size=574*MB;assert(sum()==(long long)(574*MB));           /* part in use */
        count=2;runs[1].at=100*MB;runs[1].size=MB;assert(sum()==(long long)(575*MB));       /* the console's case */
        count=384;for(int k=0;k<384;k++) {runs[k].at=2*k*MB;runs[k].size=MB;}
        assert(sum()==(long long)(384*MB));                                                 /* in pieces */
    }
    count=0;
    empty=0;assert(sum()==0);empty=-12;assert(sum()==0);empty=-35;assert(sum()==0);         /* full */
    empty=-9;assert(sum()==-1);empty=1;assert(sum()==-1);                                   /* the query itself fails */
    /* counted only after a raise that worked, at most 640 MB, and walked at most every 250 ms */
    empty=0;count=1;runs[0].at=0;runs[0].size=POOL;ioctls=0;
    assert(pw_minipool_free()==-1&&!ioctls);
    pw_minipool_raised=1;
    assert(pw_minipool_free()==(long long)(640*MB)&&ioctls);
    runs[0].size=100*MB;ioctls=0;clock_us+=249999;
    assert(pw_minipool_free()==(long long)(640*MB)&&!ioctls);
    clock_us+=1;
    assert(pw_minipool_free()==(long long)(100*MB)&&ioctls);
    switch_on=0;clock_us+=250000;
    assert(pw_minipool_free()==-1);
    puts("PASS: mini-app pool free bytes");
    return 0;
}
"""
with tempfile.TemporaryDirectory() as temporary:
    out = pathlib.Path(temporary)
    (out / 't.c').write_text(CODE)
    subprocess.run([shutil.which('clang') or shutil.which('cc'), '-std=gnu11', '-Wall', '-Wextra', '-Werror',
                    str(out / 't.c'), '-o', str(out / 't')], check=True)
    subprocess.run([str(out / 't')], check=True)
    # only the first count warns, and only under 640 MB free; -1: the query itself fails
    for free, used in ((768, None), (640, None), (639, 129), (576, 192), (0, 768), (-1, None)):
        log = subprocess.run([str(out / 't'), str(free)], check=True, stderr=subprocess.PIPE, text=True).stderr
        low = [line for line in log.splitlines() if 'minipool low' in line]
        assert len(low) == (used is not None), (free, log)
        assert used is None or f'low: {used} of 768 MB already in use' in low[0], (free, log)
    print('PASS: mini-app pool low warning')
