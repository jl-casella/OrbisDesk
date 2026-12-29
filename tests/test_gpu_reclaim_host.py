#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""A GPU buffer nothing can hold gets the direct memory Wine's decommits kept, then one more try. Wine's side
(tools/build-audio-ps4.py: pw_direct_reclaim, pw_direct_reclaim_gpu) and RADV's (tools/vk-h0/patch-crema-reclaim.py, with
patch-crema-pieces.py's helpers) are taken from their sources and run against a first-fit model of direct memory."""
from pathlib import Path
import subprocess
import tempfile

root = Path(__file__).resolve().parents[1]


def cut(text, start, end):
    first = text.index(start)
    return text[first:text.index(end, first)].replace('\\\\n', '\\n')


wine = (root/'tools/build-audio-ps4.py').read_text()
flags = cut(wine, 'static unsigned int pw_direct_kept;', 'static size_t pw_direct_reclaim( size_t want )')
reclaim = cut(wine, 'static size_t pw_direct_reclaim( size_t want )', '/* run-0071 (PEAK, Unity 6): Level_131')
gpu = cut(wine, '__attribute__((visibility("default"))) size_t pw_direct_reclaim_gpu( void )', 'static int pw_direct_map( char')
pieces = cut((root/'tools/vk-h0/patch-crema-pieces.py').read_text(), '/* OrbisDesk: GPU buffer pieces (see', '/* Maps [offset')
patch = (root/'tools/vk-h0/patch-crema-reclaim.py').read_text()
retry = cut(patch, "/* Wine's virtual.c (tools/build-audio-ps4.py)", 'int\nac_drm_bo_alloc(')

code = r'''
#define _GNU_SOURCE
#include <assert.h>
#include <pthread.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
typedef int BOOL;
#define ARRAY_SIZE(x) (sizeof(x)/sizeof((x)[0]))
#define VPROT_COMMITTED 0x20
#define PAGE 0x4000ul
#define PAGES 8192                      /* 128 MiB of direct memory */
static size_t host_page_size = PAGE;
static BOOL process_exiting;
static sigset_t server_block_set;
static pthread_mutex_t virtual_mutex;
static int errs, logs;
static void err_line(const char *format, ...) { (void)format; errs++; }
#define ERR(...) err_line(__VA_ARGS__)
#define ps4_log(...) (++logs)

static unsigned char used[PAGES], vprot[PAGES];
static int allocs, scans;
size_t sceKernelGetDirectMemorySize(void) { return PAGES * PAGE; }
int sceKernelAllocateDirectMemory(long s, long e, size_t l, size_t al, int t, long *o)
{
    size_t n = l / PAGE, k; (void)t;
    allocs++;
    for (long p = s / PAGE; p + (long)n <= e / (long)PAGE; p += al / PAGE)
    {
        for (k = 0; k < n && !used[p + k]; k++);
        if (k == n) { memset(used + p, 1, n); *o = p * PAGE; return 0; }
    }
    return (int)0x80020023;
}
int sceKernelReleaseDirectMemory(long s, size_t l) { memset(used + s / PAGE, 0, l / PAGE); return 0; }

/* Wine's view: address BASE + n pages is backed by direct page n, in one record per run */
#define BASE ((char *)0x10000000)
static struct pw_direct { char *base; size_t size; long offset; } pw_directs[32768];
static unsigned int pw_direct_count;
static int refuse;
static unsigned char get_host_page_vprot(const char *p) { scans++; return vprot[(p - BASE) / PAGE]; }
''' + flags + r'''
static void pw_rereserve(void *addr, size_t size)
{
    long p = ((char *)addr - BASE) / PAGE, n = size / PAGE;
    assert(pw_direct_native && pw_direct_reclaim_quiet);
    if (refuse) { pw_direct_release_failures++; return; }
    for (unsigned i = 0; i < pw_direct_count; i++)
    {
        struct pw_direct *d = &pw_directs[i], old = *d;
        if (d->base > (char *)addr || d->base + d->size < (char *)addr + size) continue;
        d->size = (char *)addr - old.base;
        if (old.base + old.size > (char *)addr + size)
            pw_directs[pw_direct_count++] = (struct pw_direct){(char *)addr + size,
                old.base + old.size - ((char *)addr + size), 0};
        if (!d->size) *d = pw_directs[--pw_direct_count];
        break;
    }
    for (long i = p; i < p + n; i++) { assert(used[i] && !(vprot[i] & VPROT_COMMITTED)); used[i] = 0; }
}
''' + reclaim + gpu + r'''
#define MIN2(a, b) ((a) < (b) ? (a) : (b))
#define MAX2(a, b) ((a) > (b) ? (a) : (b))
#define PS4_PAGE 0x4000ull
#define PS4_TAIL 0x4000ull
static uint64_t util_next_power_of_two64(uint64_t v) { uint64_t p = 1; while (p < v) p <<= 1; return p; }
struct ps4_pw_piece;
struct amdgpu_bo { uint64_t size; off_t phys; unsigned pw_npieces; struct ps4_pw_piece *pw_pieces; };
''' + pieces + retry + r'''
/* all of direct memory is Wine's: `keep` of every `each` pages stay committed, the rest were decommitted and kept */
static void setup(int keep, int each)
{
    memset(used, 1, sizeof(used));
    for (int i = 0; i < PAGES; i++) vprot[i] = i % each < keep ? VPROT_COMMITTED : 0;
    pw_directs[0] = (struct pw_direct){BASE, PAGES * PAGE, 0};
    pw_direct_count = 1; pw_direct_kept = 1; pw_direct_release_failures = 0;
    allocs = scans = logs = refuse = 0;
}
static long free_pages(void) { long n = 0; for (int i = 0; i < PAGES; i++) n += !used[i]; return n; }
static void drop(struct amdgpu_bo *bo)
{
    if (bo->pw_npieces) { ps4_pw_release_pieces(bo->pw_pieces, bo->pw_npieces); free(bo->pw_pieces); }
    bo->pw_npieces = 0; bo->pw_pieces = NULL;
}
static int hold, held;
static void *holder(void *arg)
{
    (void)arg;
    pthread_mutex_lock(&virtual_mutex);
    __atomic_store_n(&held, 1, __ATOMIC_SEQ_CST);
    while (__atomic_load_n(&hold, __ATOMIC_SEQ_CST)) usleep(1000);
    pthread_mutex_unlock(&virtual_mutex);
    return NULL;
}
static void *lock_probe(void *arg)
{
    *(int *)arg = pthread_mutex_trylock(&virtual_mutex);
    if (!*(int *)arg) pthread_mutex_unlock(&virtual_mutex);
    return NULL;
}

int main(void)
{
    const int fail = (int)0x80020023;
    pthread_mutexattr_t attr;
    pthread_t t;
    sigset_t before, after;
    int busy;

    pthread_mutexattr_init(&attr);
    pthread_mutexattr_settype(&attr, PTHREAD_MUTEX_RECURSIVE);
    pthread_mutex_init(&virtual_mutex, &attr);
    sigemptyset(&server_block_set); sigaddset(&server_block_set, SIGUSR1);

    /* one range fits once the kept pages are back; committed pages are never given back (asserted in the model) */
    setup(1024, 2048);
    struct amdgpu_bo bo = {.size = 8ull << 20};
    assert(ps4_pw_reclaim_retry(&bo, PS4_PAGE, 0, fail) == 0);
    assert(allocs == 1 && !bo.pw_npieces && logs == 1);
    assert(free_pages() == PAGES / 2 - (long)((bo.size + PS4_TAIL) / PAGE));

    /* only 2 MiB gaps come back: the second try is made of pieces */
    setup(128, 256);
    assert(ps4_pw_reclaim_retry(&bo, PS4_PAGE, 0, fail) == 0 && bo.pw_npieces > 1);
    drop(&bo);
    assert(free_pages() == PAGES / 2);

    /* nothing kept since the last reclaim: no scan, no new try, the first failure stands */
    setup(1, 2); pw_direct_kept = 0;
    assert(ps4_pw_reclaim_retry(&bo, PS4_PAGE, 0, fail) == fail && !allocs && !scans && !logs);
    /* everything still committed: one scan, and none the next time */
    setup(1, 1);
    assert(ps4_pw_reclaim_retry(&bo, PS4_PAGE, 0, fail) == fail && !allocs && scans);
    scans = 0;
    assert(ps4_pw_reclaim_retry(&bo, PS4_PAGE, 0, fail) == fail && !scans);
    /* freed, and still too small: the first failure stands and no piece is left behind */
    setup(128, 256);
    struct amdgpu_bo big = {.size = 100ull << 20};
    assert(ps4_pw_reclaim_retry(&big, PS4_PAGE, 0, fail) == fail && !big.pw_npieces && free_pages() == PAGES / 2);
    /* the kernel refuses the release: no new try on memory in doubt */
    setup(128, 256); refuse = 1;
    assert(ps4_pw_reclaim_retry(&bo, PS4_PAGE, 0, fail) == fail && !allocs);

    /* this thread's own commit in progress: its bounds and the kept pages stay as they are */
    setup(128, 256); pw_commit_lo = BASE; pw_commit_hi = BASE + PAGE;
    pthread_mutex_lock(&virtual_mutex);
    assert(!pw_direct_reclaim_gpu() && pw_commit_lo == BASE && pw_commit_hi == BASE + PAGE && !free_pages());
    pthread_mutex_unlock(&virtual_mutex);
    pw_commit_lo = pw_commit_hi = NULL;
    /* the title is ending */
    process_exiting = 1; assert(!pw_direct_reclaim_gpu() && !free_pages()); process_exiting = 0;

    /* another thread keeps Wine's lock (it may be waiting for RADV's): give up, never deadlock */
    hold = 1;
    pthread_sigmask(SIG_SETMASK, NULL, &before);
    assert(!pthread_create(&t, NULL, holder, NULL));
    while (!__atomic_load_n(&held, __ATOMIC_SEQ_CST)) usleep(1000);
    assert(!pw_direct_reclaim_gpu() && !scans && !free_pages());
    pthread_sigmask(SIG_SETMASK, NULL, &after);
    assert(sigismember(&before, SIGUSR1) == sigismember(&after, SIGUSR1));
    __atomic_store_n(&hold, 0, __ATOMIC_SEQ_CST);
    pthread_join(t, NULL);

    /* and with the lock free again it works, leaving the lock, the signal mask and the flags as they were */
    assert(pw_direct_reclaim_gpu() == PAGES / 2 * PAGE);
    pthread_sigmask(SIG_SETMASK, NULL, &after);
    assert(!sigismember(&after, SIGUSR1) && !pw_commit_lo && !pw_commit_hi);
    assert(!pw_direct_native && !pw_direct_reclaim_quiet);
    assert(!pthread_create(&t, NULL, lock_probe, &busy) && !pthread_join(t, NULL) && !busy);

    /* more than the 4096 runs of one round: taken in rounds */
    setup(1, 2); pw_direct_count = 0;
    for (int i = 0; i < PAGES; i += 2) pw_directs[pw_direct_count++] = (struct pw_direct){BASE + i * PAGE, 2 * PAGE, 0};
    assert(pw_direct_reclaim_gpu() == PAGES / 2 * PAGE);

    assert(!errs);  /* RADV's threads are not Wine's: nothing was logged through Wine */
    puts("PASS GPU reclaim: kept memory back and one more try; busy lock, own commit and nothing kept leave the failure");
    return 0;
}
'''
with tempfile.TemporaryDirectory() as temporary:
    path = Path(temporary)
    (path/'check.c').write_text(code)
    subprocess.run(['cc', '-std=gnu11', '-Wall', '-Wextra', '-Werror', '-Wno-sign-compare', '-O1', '-g', '-pthread',
                    '-fsanitize=address,undefined', str(path/'check.c'), '-o', str(path/'check')], check=True)
    subprocess.run([str(path/'check')], check=True, timeout=30)

# the script runs after the mini-app pool's, whose last resort stays behind the reclaim
build = (root/'tools/vk-h0/build-mesa.sh').read_text()
order = [build.index('patch-crema-%s.py' % name) for name in ('pieces', 'minipool', 'reclaim')]
assert order == sorted(order)
print('patch-crema-reclaim: ok')
