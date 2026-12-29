#!/usr/bin/env python3
"""RtlWaitOnAddress against its wakers: Wine's own functions, with and without tools/wine_wait_address.py.

The host list_remove() pauses inside a waker, where the race is, so that a wait that times out ends there. A waiter that
returns overwrites the stack its entry was on, as any later call does. Stock Wine must be caught using such an entry
(otherwise the test proves nothing), the patched functions never. A second run has no pauses and counts lost wakes.
"""
import argparse, pathlib, subprocess, sys, tempfile

ROOT = pathlib.Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / 'tools'))
import wine_wait_address

parser = argparse.ArgumentParser()
parser.add_argument('--source', type=pathlib.Path, default=ROOT / '.deps/wine/source/dlls/ntdll/sync.c')
text = parser.parse_args().source.read_text(encoding='utf-8')


def functions(source):
    return source[source.index('struct futex_entry\n'):
                  source.index('/*************************************************************************\n'
                               ' *           RtlInitializeSListHead')]


HARNESS = r'''
#define _GNU_SOURCE
#include <errno.h>
#include <pthread.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
typedef int NTSTATUS, BOOL, LONG; typedef unsigned int DWORD, ULONG; typedef unsigned char UCHAR;
typedef unsigned short USHORT; typedef uint64_t ULONG64; typedef size_t SIZE_T; typedef void *HANDLE;
typedef uintptr_t ULONG_PTR, DWORD_PTR; typedef struct { long long QuadPart; } LARGE_INTEGER;
#define WINAPI
#define TRUE 1
#define FALSE 0
#define STATUS_SUCCESS 0
#define STATUS_ALERTED 0x101
#define STATUS_TIMEOUT 0x102
#define STATUS_INVALID_PARAMETER -1
#define ARRAY_SIZE(x) (sizeof(x) / sizeof((x)[0]))
#define TRACE(...) do { } while (0)
#define YieldProcessor() sched_yield()
#define InterlockedCompareExchange(p, v, c) __sync_val_compare_and_swap( p, c, v )
#define InterlockedExchange(p, v) __atomic_exchange_n( p, v, __ATOMIC_SEQ_CST )
#define ReadPointerAcquire(p) __atomic_load_n( p, __ATOMIC_ACQUIRE )
#define WritePointerRelease(p, v) __atomic_store_n( p, v, __ATOMIC_RELEASE )
struct list { struct list *next, *prev; };
#define LIST_ENTRY(e, type, field) ((type *)((char *)(e) - offsetof( type, field )))
#define LIST_FOR_EACH_ENTRY(c, l, type, field) \
    for ((c) = LIST_ENTRY( (l)->next, type, field ); &(c)->field != (l); (c) = LIST_ENTRY( (c)->field.next, type, field ))
#define LIST_FOR_EACH_ENTRY_SAFE(c, n, l, type, field) \
    for ((c) = LIST_ENTRY( (l)->next, type, field ), (n) = LIST_ENTRY( (c)->field.next, type, field ); \
         &(c)->field != (l); (c) = (n), (n) = LIST_ENTRY( (n)->field.next, type, field ))
static void list_init( struct list *l ) { l->next = l->prev = l; }
static void list_add_tail( struct list *l, struct list *e ) { e->next = l; e->prev = l->prev; l->prev->next = e; l->prev = e; }

static int pauses, used_after_return;
static __thread int waking;
static __thread DWORD self;
static DWORD GetCurrentThreadId(void) { return self; }

static void list_remove( struct list *e )
{
    struct list *next = e->next, *prev = e->prev;
    if (pauses && waking)
    {
        usleep( 3000 );
        /* the queue's lock is held: only a waiter that already returned can have changed its entry */
        if (*(struct list * volatile *)&e->next != next || *(struct list * volatile *)&e->prev != prev)
            __atomic_add_fetch( &used_after_return, 1, __ATOMIC_SEQ_CST );
    }
    next->prev = prev; prev->next = next;
}

/* one auto-reset flag per thread, as NtAlertThreadByThreadId has */
#define THREADS 8
static struct { pthread_mutex_t m; pthread_cond_t c; int set; } alerts[THREADS + 1];
static void NtAlertThreadByThreadId( HANDLE tid )
{
    DWORD i = (DWORD)(ULONG_PTR)tid;
    if (!i || i > THREADS) { __atomic_add_fetch( &used_after_return, 1, __ATOMIC_SEQ_CST ); return; }
    pthread_mutex_lock( &alerts[i].m ); alerts[i].set = 1;
    pthread_cond_signal( &alerts[i].c ); pthread_mutex_unlock( &alerts[i].m );
}
static void NtAlertMultipleThreadByThreadId( HANDLE *tids, unsigned int n, void *a, void *b )
{ (void)a; (void)b; while (n--) NtAlertThreadByThreadId( *tids++ ); }
static NTSTATUS NtWaitForAlertByThreadId( const void *addr, const LARGE_INTEGER *timeout )
{
    struct timespec t; int r = 0; NTSTATUS ret;
    (void)addr;
    clock_gettime( CLOCK_REALTIME, &t );
    if (timeout) { t.tv_nsec += timeout->QuadPart * -100; t.tv_sec += t.tv_nsec / 1000000000; t.tv_nsec %= 1000000000; }
    pthread_mutex_lock( &alerts[self].m );
    while (!alerts[self].set && r != ETIMEDOUT)
        r = timeout ? pthread_cond_timedwait( &alerts[self].c, &alerts[self].m, &t )
                    : pthread_cond_wait( &alerts[self].c, &alerts[self].m );
    ret = alerts[self].set ? STATUS_ALERTED : STATUS_TIMEOUT; alerts[self].set = 0;
    pthread_mutex_unlock( &alerts[self].m );
    return ret;
}
''' + '\n@FUNCTIONS@\n' + r'''
static int value, stop, timeouts;

static __attribute__((noinline)) void overwrite_stack(void)
{ volatile char s[2048]; memset( (char *)s, 0xaa, sizeof(s) ); __asm__ volatile( "" : : "r"(s) : "memory" ); }

static void *timed_waiter( void *arg )
{
    LARGE_INTEGER t = { -10000 };  /* 1 ms, shorter than the waker's pause */
    int same = 0;
    self = (ULONG_PTR)arg;
    while (!__atomic_load_n( &stop, __ATOMIC_SEQ_CST ))
    {
        if (RtlWaitOnAddress( &value, &same, 4, &t ) == STATUS_TIMEOUT) __atomic_add_fetch( &timeouts, 1, __ATOMIC_SEQ_CST );
        overwrite_stack();
        usleep( 4000 );  /* the entry's stack keeps the pattern while the waker is still pausing */
    }
    return NULL;
}

static int turn;
static void *turn_waiter( void *arg )
{
    int seen = 0;
    self = (ULONG_PTR)arg;
    while (seen < 20000)
    {
        int now = __atomic_load_n( &turn, __ATOMIC_SEQ_CST );
        if (now == seen) RtlWaitOnAddress( &turn, &seen, 4, NULL );
        else seen = now;
    }
    return NULL;
}

int main(void)
{
    pthread_t t[THREADS];
    int i;
    for (i = 0; i <= THREADS; i++) { pthread_mutex_init( &alerts[i].m, NULL ); pthread_cond_init( &alerts[i].c, NULL ); }
    pauses = 1;
    for (i = 0; i < 2; i++) pthread_create( &t[i], NULL, timed_waiter, (void *)(ULONG_PTR)(i + 1) );
    waking = 1;
    for (i = 0; i < 1000 && !used_after_return; i++)
    {
        WAKE( &value );
        usleep( 500 );
    }
    if (used_after_return) { printf( "CAUGHT after %d wakes\n", i ); fflush( stdout ); _exit( 3 ); }
    __atomic_store_n( &stop, 1, __ATOMIC_SEQ_CST );
    for (i = 0; i < 2; i++) pthread_join( t[i], NULL );
    if (!timeouts) { puts( "no wait timed out" ); return 1; }

    pauses = 0; alarm( 40 );  /* a lost wake leaves a waiter asleep for good */
    for (i = 0; i < THREADS; i++) pthread_create( &t[i], NULL, turn_waiter, (void *)(ULONG_PTR)(i + 1) );
    for (i = 0; i < 20000; i++) { __atomic_add_fetch( &turn, 1, __ATOMIC_SEQ_CST ); RtlWakeAddressAll( &turn ); }
    for (i = 0; i < THREADS; i++) pthread_join( t[i], NULL );
    printf( "clean, %d timeouts, no lost wake\n", timeouts );
    return 0;
}
'''


def run(name, body, flags=()):
    with tempfile.TemporaryDirectory() as folder:
        source = pathlib.Path(folder, name + '.c'); program = source.with_suffix('')
        source.write_text(HARNESS.replace('@FUNCTIONS@', body), encoding='utf-8')
        subprocess.run(['cc', '-O2', '-Wall', '-Wno-unused-function', *flags, '-pthread', str(source), '-o', str(program)],
                       check=True)
        done = subprocess.run([str(program)], capture_output=True, text=True, timeout=55)
    print(name + ':', done.returncode, done.stdout.strip(), done.stderr.strip()[-600:])
    return done.returncode


stock, fixed = functions(text), functions(wine_wait_address.patch_sync(text))
for wake in ('RtlWakeAddressSingle', 'RtlWakeAddressAll'):
    if run('stock-' + wake, stock, ['-DWAKE=' + wake]) != 3:
        raise SystemExit('FAIL: the race was not reproduced with stock Wine')
    if run('patched-' + wake, fixed, ['-DWAKE=' + wake]):
        raise SystemExit('FAIL: patched functions')
print('PASS: stock Wine uses an entry whose waiter returned; the patched functions do not, and lose no wake')
