#!/usr/bin/env python3
"""Each guest program gets its own argc/argv/wargv, however many programs a session starts.

Compiles the code tools/build-guest-hw.py puts in dlls/msvcrt/data.c, for ucrtbase and msvcrt. Wine's own functions
around it (the command line's parser, the heap, the TEB) are small stand-ins."""
import pathlib, subprocess, tempfile
ROOT = pathlib.Path(__file__).resolve().parents[1]
BUILDER = (ROOT / 'tools/build-guest-hw.py').read_text(encoding='utf-8')

# the lines of data.c that the builder replaces
DATA = r'''#include "msvcrt.h"
int* CDECL __p___argc(void) { return &MSVCRT___argc; }
char*** CDECL __p___argv(void) { return &MSVCRT___argv; }
wchar_t*** CDECL __p___wargv(void) { return &MSVCRT___wargv; }
'''
MAINARGS = r'''
void getmainargs(int *argc, char ***argv)
{
    *argc = MSVCRT___argc;
    *argv = MSVCRT___argv;
}
void wgetmainargs(int *argc, wchar_t ***wargv)
{
    *argc = MSVCRT___argc;
    *wargv = MSVCRT___wargv;
}
'''
STANDINS = r'''
#include <assert.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>
#define CDECL
#define RTL_SRWLOCK pthread_mutex_t
#define RTL_SRWLOCK_INIT PTHREAD_MUTEX_INITIALIZER
#define RtlAcquireSRWLockExclusive pthread_mutex_lock
#define RtlReleaseSRWLockExclusive pthread_mutex_unlock
#define GetProcessHeap() 0
#define HeapAlloc(heap, flags, size) malloc(size)
struct teb { void *UserReserved[6]; };
static __thread struct teb teb;
static __thread wchar_t command_line[64];
#define NtCurrentTeb() (&teb)
#define GetCommandLineW() command_line
static wchar_t *process_wargv[] = { L"explorer.exe", L"/desktop=shell", NULL };
static char *process_argv[] = { "explorer.exe", "/desktop=shell", NULL };
static int MSVCRT___argc = 2;
static char **MSVCRT___argv = process_argv;
static wchar_t **MSVCRT___wargv = process_wargv;
static wchar_t **cmdline_to_argv(const wchar_t *line, int *argc)  /* words between spaces */
{
    wchar_t **argv = calloc(8, sizeof(*argv)), *copy = wcsdup(line), *state;
    *argc = 0;
    for (wchar_t *word = wcstok(copy, L" ", &state); word; word = wcstok(NULL, L" ", &state)) argv[(*argc)++] = word;
    return argv;
}
static char **build_argv(wchar_t **wargv)
{
    char **argv = calloc(8, sizeof(*argv));
    for (int i = 0; wargv[i]; i++) { argv[i] = malloc(64); snprintf(argv[i], 64, "%ls", wargv[i]); }
    return argv;
}
'''
MAIN = r'''
#define PROGRAMS 200
static char guests[PROGRAMS];
static struct { int *argc; char ***argv; wchar_t ***wargv; } seen[PROGRAMS];

static void enter(int i)
{
    teb.UserReserved[0] = &guests[i];
    swprintf(command_line, 64, L"program.exe number %d", i);
}
static void check(int i)
{
    char name[16]; wchar_t wname[16];
    snprintf(name, sizeof(name), "%d", i);
    swprintf(wname, 16, L"%d", i);
    if (*__p___argc() != 3 || strcmp((*__p___argv())[2], name) || wcscmp((*__p___wargv())[2], wname))
    {
        fprintf(stderr, "program %d got argc=%d, last=%s\n", i + 1, *__p___argc(), (*__p___argv())[*__p___argc() - 1]);
        exit(1);
    }
#ifdef HAVE_MAINARGS
    int argc; char **argv; wchar_t **wargv;
    getmainargs(&argc, &argv);
    assert(MSVCRT___argc == argc && MSVCRT___argv == argv);  /* the exported variables */
    assert(argc == 3 && !strcmp(argv[2], name));
    wgetmainargs(&argc, &wargv);
    assert(MSVCRT___argc == argc && MSVCRT___wargv == wargv);  /* the exported variables */
    assert(argc == 3 && !wcscmp(wargv[2], wname));
#endif
}
static void *start(void *param)  /* eight threads of each program ask at once */
{
    enter((int)(size_t)param);
    check((int)(size_t)param);
    return __p___argv();
}
int main(void)
{
    for (int i = 0; i < PROGRAMS; i++)
    {
        pthread_t threads[8]; void *got[8];
        for (int k = 0; k < 8; k++) assert(!pthread_create(&threads[k], NULL, start, (void *)(size_t)i));
        for (int k = 0; k < 8; k++) { assert(!pthread_join(threads[k], &got[k])); assert(got[k] == got[0]); }
        enter(i);
        check(i);
        seen[i].argc = __p___argc(); seen[i].argv = __p___argv(); seen[i].wargv = __p___wargv();
    }
    /* what each program holds is still its own, at the same address */
    for (int i = 0; i < PROGRAMS; i++)
    {
        enter(i);
        check(i);
        assert(seen[i].argc == __p___argc() && seen[i].argv == __p___argv() && seen[i].wargv == __p___wargv());
    }
    /* a thread of no guest: the process's */
    teb.UserReserved[0] = NULL;
    assert(__p___argc() == &MSVCRT___argc && __p___argv() == &MSVCRT___argv && __p___wargv() == &MSVCRT___wargv);
    return 0;
}
'''

begin = BUILDER.index("revise('ucrtbase','data','#include \"msvcrt.h\"")
code = BUILDER[begin:BUILDER.index("# kernelbase: the guest's own answers.", begin)]
sources = {'ucrtbase': DATA, 'msvcrt': DATA + MAINARGS}
def revise(module, unit, old, new, why, source=None):
    assert unit == 'data' and sources[module].count(old) == 1, (module, old)
    sources[module] = sources[module].replace(old, new)
exec(code, {'revise': revise})

with tempfile.TemporaryDirectory() as temporary:
    for module, text in sources.items():
        text = text.replace('#include "msvcrt.h"\n', STANDINS, 1).replace('#include <winternl.h>\n', '')
        source, binary = pathlib.Path(temporary) / f'{module}.c', pathlib.Path(temporary) / module
        source.write_text(('#define HAVE_MAINARGS\n' if module == 'msvcrt' else '') + text + MAIN, encoding='utf-8')
        subprocess.run(['cc', '-std=gnu11', '-D_GNU_SOURCE', '-Wall', '-Wextra', '-Werror', '-pthread',
                        '-fsanitize=undefined', '-fno-sanitize-recover=all', str(source), '-o', str(binary)], check=True)
        subprocess.run([str(binary)], check=True)
        print(f'PASS {module}: 200 programs keep their own arguments')
