#!/usr/bin/env python3
"""platform/ps4/pw_qpc64.inc.c, the code the 64-bit ntdll.dll gets, and pw_wow64_qpc.inc.c, which takes it to the wow64.dll
of 32-bit programs, with a simulated clock and with the host's TSC.

Simulated: the setting, how often Wine's clock is asked, its value against Wine's, a TSC of another rate, one that jumps
back, a thread that ended inside the calibration, a yield whose system calls lose the registers the PS4's do. Real: eight threads, no value smaller than one another thread had.
"""
import pathlib, subprocess, tempfile

ROOT = pathlib.Path(__file__).resolve().parents[1]
CODE = r'''
#define _GNU_SOURCE
#include <assert.h>
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <wchar.h>
typedef int BOOL, NTSTATUS, LONG; typedef unsigned long ULONG_PTR; typedef long long LONGLONG; typedef unsigned long long ULONGLONG;
typedef wchar_t WCHAR; typedef union { LONGLONG QuadPart; } LARGE_INTEGER;
typedef struct { unsigned short Length, MaximumLength; WCHAR *Buffer; } UNICODE_STRING;
#define STATUS_SUCCESS 0
#define STATUS_NO_YIELD_PERFORMED 0x40000024
#define TRUE 1
#define FALSE 0
struct peb { void *ProcessParameters; }; struct teb { struct peb *Peb; };
#ifdef WOW
#define PW_QPC64_SETTING L"PW_WOW64_FAST_QPC_HZ"
#else
#define PW_QPC64_SETTING L"PW_FAST_QPC_HZ"
#endif
static struct peb peb; static struct teb teb = { &peb };
static struct teb *NtCurrentTeb(void) { return &teb; }
static const WCHAR *setting;
static void RtlInitUnicodeString( UNICODE_STRING *s, const WCHAR *w ) { s->Buffer = (WCHAR *)w; }
static NTSTATUS RtlQueryEnvironmentVariable_U( void *env, UNICODE_STRING *name, UNICODE_STRING *value )
{
    (void)env; assert( !wcscmp( name->Buffer, PW_QPC64_SETTING ) );
    if (!setting) return -1;
    if (wcslen( setting ) * sizeof(WCHAR) > value->MaximumLength) return -2;
    value->Length = wcslen( setting ) * sizeof(WCHAR); memcpy( value->Buffer, setting, value->Length );
    return 0;
}
static int simulated = 1; static ULONGLONG sim_tsc, sim_clock; static int asked;
static ULONGLONG real_tsc(void) { unsigned lo, hi; __asm__ volatile( "lfence; rdtsc; lfence" : "=a"(lo), "=d"(hi) :: "memory" ); return (ULONGLONG)hi << 32 | lo; }
static ULONGLONG real_clock(void) { struct timespec t; clock_gettime( CLOCK_MONOTONIC, &t ); return t.tv_sec * 10000000ull + t.tv_nsec / 100; }
#define PW_QPC64_TSC() (simulated ? sim_tsc : real_tsc())
static NTSTATUS NtQueryPerformanceCounter( LARGE_INTEGER *c, void *f )
{ (void)f; __atomic_add_fetch( &asked, 1, __ATOMIC_RELAXED ); c->QuadPart = simulated ? sim_clock : real_clock(); return 0; }
#ifdef WOW
#undef PW_QPC64_SETTING  /* the file gives its own */
#include "pw_wow64_qpc.inc.c"
static BOOL counter( LARGE_INTEGER *c )
{
    LARGE_INTEGER f = { 0 }; BOOL ret = pw_wow64_qpc( c, &f );
    assert( f.QuadPart == (ret ? 10000000 : 0) && pw_wow64_fast_crossings() == ret ); return ret;
}
#else
#include "pw_qpc64.inc.c"
#define counter pw_qpc64
#endif

static void reset( const WCHAR *value )
{
    setting = value; pw_qpc64_state = pw_qpc64_seq = pw_qpc64_good = 0; pw_qpc64_hz = pw_qpc64_tsc = pw_qpc64_clock = 0;
    pw_qpc64_last = 0; asked = 0; sim_tsc = 5000000000ull; sim_clock = 70000000;
}
static LONGLONG ask(void) { LARGE_INTEGER c; assert( counter( &c ) ); return c.QuadPart; }
#ifdef WOW
static __attribute__((noinline)) BOOL yield( NTSTATUS *status ) { return pw_wow64_yield( status ); }
#endif
static void run( unsigned ms, unsigned tsc_per_ms )  /* a call each ms, never back, near Wine's clock */
{
    LONGLONG last = pw_qpc64_last;
    while (ms--)
    {
        LONGLONG now;
        sim_tsc += tsc_per_ms; sim_clock += 10000; now = ask();
        assert( now >= last ); assert( llabs( now - (LONGLONG)sim_clock ) <= 1000 ); last = now;
    }
}
static LONGLONG shared; static int bad;
static void *reader( void *arg )
{
    int i; (void)arg;
    for (i = 0; i < 1500000; i++)
    {
        LONGLONG before = __atomic_load_n( &shared, __ATOMIC_ACQUIRE ), now = ask();
        if (now < before) __atomic_add_fetch( &bad, 1, __ATOMIC_RELAXED );
        while (now > before && !__atomic_compare_exchange_n( &shared, &before, now, 0, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE )) {}
    }
    return NULL;
}
int main(void)
{
    static const WCHAR *const off[] = { NULL, L"", L"0", L"1", L"16000000x0", L"99999999999" };
    LARGE_INTEGER c; pthread_t t[8]; WCHAR hz[24]; ULONGLONG t0, c0, rate; LONGLONG value; int i, n;

#ifdef WOW
    assert( !pw_wow64_qpc( NULL, NULL ) );
    reset( L"1600000000" ); peb.ProcessParameters = &peb; ask();
    for (i = 0; i < 3; i++) { NTSTATUS s = -1; assert( yield( &s ) && (!s || s == STATUS_NO_YIELD_PERFORMED) ); }
    peb.ProcessParameters = NULL;
#endif
    reset( L"1600000000" ); assert( !counter( &c ) && !pw_qpc64_state );  /* no process parameters yet */
    peb.ProcessParameters = &peb;
    for (i = 0; i < 6; i++) { reset( off[i] ); assert( !counter( &c ) && pw_qpc64_state == 1 && !asked ); }

    reset( L"1600000000" ); run( 1000, 1600000 ); n = asked; run( 10000, 1600000 );
    assert( asked - n >= 35 && asked - n <= 45 );            /* 10,000 calls in 10 s: about 4 a second */
    n = asked; run( 20, 1600000 ); assert( asked - n <= 1 );
    sim_clock += 300000000; sim_tsc += 48000000000ull; run( 1000, 1600000 );           /* 30 s without a call */
    sim_tsc = 1000; run( 1000, 1600000 ); assert( pw_qpc64_good );                    /* the TSC starts again */

    reset( L"1600000000" ); run( 5000, 1700000 ); assert( asked == 5000 && !pw_qpc64_good );  /* another rate */

    reset( L"1600000000" ); run( 1000, 1600000 ); pw_qpc64_seq++; n = asked;          /* ended while calibrating */
    run( 1000, 1600000 ); assert( asked - n == 1000 );

    simulated = 0; t0 = real_tsc(); c0 = real_clock();
    nanosleep( &(struct timespec){ 1, 0 }, NULL );
    rate = (real_tsc() - t0) * 10000000ull / (real_clock() - c0);
    swprintf( hz, 24, L"%llu", rate ); reset( hz );
    ask(); nanosleep( &(struct timespec){ 0, 150000000 }, NULL ); ask();
    for (i = 0; i < 8; i++) pthread_create( &t[i], NULL, reader, NULL );
    for (i = 0; i < 8; i++) pthread_join( t[i], NULL );
    value = ask();
    printf( "tsc=%llu Hz, 12000000 calls in 8 threads, Wine's clock asked %d times, %d smaller, off by %lld (100 ns)\n",
            rate, asked, bad, value - (LONGLONG)real_clock() );
    /* WSL's clock can change its rate against the TSC by some percent within the second this takes. Wine's clock is
     * used then, as it should be; what never changes is that no thread sees a smaller value. */
    c0 = (real_tsc() - t0) * 10000000ull / (real_clock() - c0);
    fflush( stdout ); assert( !bad );
    if (c0 > rate - rate / 5000 && c0 < rate + rate / 5000) assert( pw_qpc64_good && asked < 200000 );
    else printf( "the host's clock changed its rate (%llu Hz now): Wine's clock was used\n", c0 );
    puts( "PASS: off unless configured, close to Wine's clock, never back, falls back to it" );
    return 0;
}
'''
# The PS4's kernel does not keep r8, r9 and r10 over a system call; Linux does, so the call is replaced by one that loses them.
WOW = (ROOT / 'platform/ps4/pw_wow64_qpc.inc.c').read_text(encoding='utf-8')
assert WOW.count('"syscall; ') == 1
# without the registers a call keeps, the compiler has only those for a value it needs afterwards
KEPT = ['-ffixed-' + name for name in ('rbx', 'rbp', 'r12', 'r13', 'r14', 'r15')]
with tempfile.TemporaryDirectory() as folder:
    pathlib.Path(folder, 'pw_wow64_qpc.inc.c').write_text(WOW.replace('"syscall; ',
        '"xorl %%r8d,%%r8d; xorl %%r9d,%%r9d; xorl %%r10d,%%r10d; xorl %%ecx,%%ecx; xorl %%r11d,%%r11d; clc; '), encoding='utf-8')
    source = pathlib.Path(folder, 'check.c'); program = source.with_suffix('')
    source.write_text(CODE, encoding='utf-8')
    for name, flags in (('64-bit', []), ('32-bit', ['-DWOW', *KEPT])):
        subprocess.run(['cc', '-O2', '-Wall', '-Wextra', '-Werror', *flags, '-I' + str(ROOT / 'platform/ps4'), str(source),
                        '-pthread', '-o', str(program)], check=True)
        print(name, flush=True)
        subprocess.run([str(program)], check=True, timeout=55)
