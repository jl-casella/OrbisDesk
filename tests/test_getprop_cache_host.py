#!/usr/bin/env python3
"""GetProp's answers kept for the process: the functions tools/build-win32u-ps4.py puts in Wine's window.c.

A stored value stands in for the wine server. A thread that ended while it held the cache's lock must cost only the
cache: the title's programs share the lock, and a program's exit ends its other threads wherever they are.
"""
import pathlib, subprocess, tempfile

ROOT = pathlib.Path(__file__).resolve().parents[1]
builder = (ROOT / 'tools/build-win32u-ps4.py').read_text(encoding='utf-8')
start = builder.index('/* OrbisDesk 06.77: GetProp answers kept')
functions = builder[start:builder.index("''','GetProp answers kept", start)]

HARNESS = r'''
#define _GNU_SOURCE
#include <assert.h>
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <time.h>
#include <unistd.h>
typedef void *HWND, *HANDLE; typedef uint16_t WCHAR, WORD; typedef uint32_t DWORD;
typedef int BOOL, LONG; typedef uintptr_t ULONG_PTR;
#define WINAPI
#define TRUE 1
#define FALSE 0
#define LOWORD(x) ((WORD)(ULONG_PTR)(x))
#define IS_INTRESOURCE(x) (((ULONG_PTR)(x) >> 16) == 0)
#define ReadNoFence(p) __atomic_load_n( p, __ATOMIC_RELAXED )
#define InterlockedIncrement(p) __atomic_add_fetch( p, 1, __ATOMIC_SEQ_CST )
static int lstrlenW( const WCHAR *s ) { int n = 0; while (s[n]) n++; return n; }
static WCHAR upper( WCHAR c ) { return c >= 'a' && c <= 'z' ? c - 32 : c; }
static int wcsicmp( const WCHAR *a, const WCHAR *b )
{ while (*a && upper( *a ) == upper( *b )) a++, b++; return upper( *a ) - upper( *b ); }
static void lstrcpynW( WCHAR *d, const WCHAR *s, int n ) { while (--n > 0 && *s) *d++ = *s++; *d = 0; }
static DWORD ticks;
static DWORD NtGetTickCount(void) { return __atomic_load_n( &ticks, __ATOMIC_SEQ_CST ); }
#define OTHER ((HWND)0x999)  /* another process's window */
static HWND is_current_process_window( HWND hwnd ) { return hwnd == OTHER ? 0 : hwnd; }
struct request { HWND window; WORD atom; };
struct reply { ULONG_PTR data; };
static ULONG_PTR stored; static int requests, refuse;
static int server( struct reply *reply )
{
    __atomic_add_fetch( &requests, 1, __ATOMIC_SEQ_CST );
    if (refuse) return 1;
    reply->data = __atomic_load_n( &stored, __ATOMIC_SEQ_CST );
    return 0;
}
#define SERVER_START_REQ(name) { struct request r_ = {0}, *req = &r_; struct reply p_ = {0}, *reply = &p_;
#define SERVER_END_REQ }
#define wine_server_user_handle(h) (h)
#define wine_server_add_data(r, data, size) ((void)(data))
#define wine_server_call_err(r) ((void)(r)->window, (void)(r)->atom, server( reply ))
'''
MAIN = r'''
#define WINDOW ((HWND)0x10020)
static const WCHAR name[] = {'D','d',0}, same[] = {'d','D',0};
static void set( ULONG_PTR value ) { __atomic_store_n( &stored, value, __ATOMIC_SEQ_CST ); pw_prop_changed(); }
static ULONG_PTR get( HWND hwnd, const WCHAR *str ) { return (ULONG_PTR)NtUserGetProp( hwnd, str ); }
static long completed; static int stop;
static void *reader( void *arg )
{
    while (!__atomic_load_n( &stop, __ATOMIC_SEQ_CST ))
    {
        ULONG_PTR floor = __atomic_load_n( &completed, __ATOMIC_SEQ_CST );
        assert( get( WINDOW, name ) >= floor );
    }
    return arg;
}
static void *ends_holding_the_lock( void *arg ) { pthread_mutex_lock( &pw_prop_lock ); return arg; }

int main(void)
{
    WCHAR longest[PW_PROP_NAME + 1] = {0};
    pthread_t threads[4], ended;
    int i, before;

    alarm( 40 );
    set( 5 );
    assert( get( WINDOW, name ) == 5 );
    before = requests;
    assert( get( WINDOW, same ) == 5 && requests == before );  /* kept, whatever the case */
    assert( get( WINDOW, (const WCHAR *)0x123 ) == 5 && requests == before + 1 );  /* an atom is another key */
    set( 6 );
    assert( get( WINDOW, name ) == 6 );

    stored = 7;  /* another process's SetProp: seen once the answer is over 30 ms old */
    ticks += PW_PROP_KEEP_MS;
    assert( get( WINDOW, name ) == 6 );
    ticks++;
    assert( get( WINDOW, name ) == 7 );

    before = requests;
    get( OTHER, name ); get( OTHER, name );
    for (i = 0; i < PW_PROP_NAME; i++) longest[i] = 'x';
    get( WINDOW, longest ); get( WINDOW, longest );
    assert( requests == before + 4 );  /* neither is kept */
    refuse = 1;
    assert( !get( (HWND)0x30, name ) );
    refuse = 0;
    assert( get( (HWND)0x30, name ) == 7 );  /* a failure is not kept */

    set( 0 );
    for (i = 0; i < 4; i++) assert( !pthread_create( &threads[i], NULL, reader, NULL ));
    for (i = 1; i < 20000; i++)
    {
        set( i );
        __atomic_store_n( &completed, i, __ATOMIC_SEQ_CST );
        assert( get( WINDOW, name ) == (ULONG_PTR)i );
    }
    __atomic_store_n( &stop, 1, __ATOMIC_SEQ_CST );
    for (i = 0; i < 4; i++) pthread_join( threads[i], NULL );

    assert( !pthread_create( &ended, NULL, ends_holding_the_lock, NULL ));
    pthread_join( ended, NULL );
    alarm( 5 );  /* a wait for the lock would never end */
    before = requests;
    stored = 9;
    assert( get( WINDOW, name ) == 9 && get( WINDOW, name ) == 9 && requests == before + 2 );
    puts( "PASS GetProp cache: kept answers, SetProp, 30 ms limit, concurrent sets, a thread ended holding the lock" );
    return 0;
}
'''
with tempfile.TemporaryDirectory() as folder:
    source, program = pathlib.Path(folder, 'getprop.c'), pathlib.Path(folder, 'getprop')
    source.write_text(HARNESS + functions + MAIN, encoding='utf-8')
    subprocess.run(['cc', '-std=gnu11', '-O1', '-g', '-Wall', '-Werror', '-fsanitize=address,undefined', '-pthread',
                    '-o', str(program), str(source)], check=True)
    subprocess.run([str(program)], check=True, timeout=60)
