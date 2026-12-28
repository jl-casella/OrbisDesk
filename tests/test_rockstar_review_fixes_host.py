#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Execute the emitted restore assembly and actual account/credential control flow.

Host shims cover launch failures; this does not launch a game or validate PS4.
Builders are parsed, never imported or run.
"""
import ast
from pathlib import Path
import re
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[1]
ui = (ROOT / 'native/steam/steam_bigpicture.inc.cpp').read_text()
starter = (ROOT / 'native/steam/orbis_steam_open.c').read_text()


def section(text, begin, end):
    start = text.index(begin)
    return text[start:text.index(end, start)]


def run(work, name, code):
    source = work / (name + '.cpp')
    source.write_text(code)
    binary = work / name
    subprocess.run(['clang++-19', '-std=c++17', '-O2', '-Wall', '-Wextra', '-Werror', '-Wno-unused-parameter',
                    str(source), '-o', str(binary)], check=True)
    subprocess.run([str(binary)], check=True, timeout=10)
    print(name + ': PASS', flush=True)


with tempfile.TemporaryDirectory(prefix='orbisdesk-rockstar-review-') as temp:
    work = Path(temp)
    # Compile the builder's actual C inline-assembly expression. The incoming
    # registers model a failed XRSTOR: R11 holds the result, EDX:EAX the mask.
    tree = ast.parse((ROOT / 'tools/build-wow64-world-ps4.py').read_text())
    replacements = [node for node in ast.walk(tree) if isinstance(node, ast.Call)
                    and isinstance(node.func, ast.Name) and node.func.id == 'replace'
                    and len(node.args) == 3 and isinstance(node.args[1], ast.Constant)
                    and '3:\\tfxrstor64 0xc0(%rcx)' in str(node.args[1].value)]
    assert len(replacements) == 1
    restore = ast.literal_eval(replacements[0].args[2])
    handler = next(ast.literal_eval(node.args[2]) for node in ast.walk(tree)
                   if isinstance(node, ast.Call) and isinstance(node.func, ast.Name)
                   and node.func.id == 'replace' and len(node.args) == 3
                   and isinstance(node.args[2], ast.Constant)
                   and 'static BOOL pw_restore_fault(' in str(node.args[2].value))
    target = re.search(r'RIP_sig\(sigcontext\)\s*=\s*\(ULONG_PTR\)(\w+)', handler).group(1)
    run(work, 'restore_return', r'''
#include <cassert>
#include <cstdint>
#include <cstring>
#include <initializer_list>
#define __ASM_NAME(x) x
extern "C" std::uint64_t probe(void*, std::uint64_t, std::uint32_t*);
__asm__(".text\n.globl probe\nprobe:\n"
        "mov %rdx,%r8\nmov %rdi,%rcx\nmov %rsi,%r11\nmov $7,%eax\nxor %edx,%edx\n"
        "jmp ''' + target + r'''\n"
''' + restore + r'''
        "mov %edx,(%r8)\nret\n");
int main() {
    alignas(64) unsigned char frame[0xc0 + 512] = {};
    __asm__ volatile("fxsave64 (%0)" :: "r"(frame + 0xc0) : "memory");
    for (auto expected : {std::uint64_t(0), std::uint64_t(0xc0000005), UINT64_C(0xfedcba9876543210)}) {
        for (std::uint32_t flags : {0u, 0x10000u, 0x10003u, 0x48u}) {
            std::memcpy(frame + 0xb4, &flags, sizeof(flags));
            std::uint32_t restored = 0;
            assert(probe(frame, expected, &restored) == expected);
            assert(restored == flags);
        }
    }
}
''')

    # Use the account branch as it is dispatched, including any earlier empty
    # branch that would swallow GOG, and the actual Rockstar row's identifier.
    row = section(ui, 'view.rows.push_back({"Rockstar Games account"', '\n      }')
    rockstar_id = int(row.split('kinds.push_back(')[1].split(')')[0])
    assert rockstar_id != 14  # dev's update-channel setting
    accounts = section(ui, '      } else if (kind == 12 && button == STEAM_UI_CROSS)',
                       '      } else if (kind == 4 && button == STEAM_UI_CROSS)')
    run(work, 'account_routes', r'''
#include <cassert>
#define STEAM_UI_CROSS 1
struct Shell {};
int called;
void EpicAccountScreen(Shell&) { called = 12; }
void GogAccountScreen(Shell&) { called = 13; }
void RockstarAccountScreen(Shell&) { called = 15; }
int route(int kind, unsigned button) {
    Shell shell;
    called = 0;
    if (false) {
''' + accounts + r'''
    }
    return called;
}
int main() {
    assert(route(12, 1) == 12);
    assert(route(13, 1) == 13);
    assert(route(''' + str(rockstar_id) + r''', 1) == 15);
    assert(route(14, 1) == 0);
    assert(route(13, 2) == 0);
}
''')

    # The outer starter owns cleanup irrespective of the inner plan's return
    # (registry failure, invalid plan, loader failure or completed session).
    parser = section(starter, 'static void plan_value(', 'static void report_run(')
    wrapper = section(starter, 'static int start_plan(const char *how,', "/* Wine's own service")
    run(work, 'starter_credential', r'''
#include <cassert>
#include <cstdint>
#include <cstring>
#include <cwchar>
#include <cstdlib>
#include <string>
using WCHAR = wchar_t;
using DWORD = std::uint32_t;
using HANDLE = int;
#define MAX_PATH 260
#define PLAN_DIR L"plans/"
#define GENERIC_READ 0
#define FILE_SHARE_READ 0
#define OPEN_EXISTING 0
#define FILE_ATTRIBUTE_NORMAL 0
#define INVALID_HANDLE_VALUE (-1)
#define CP_UTF8 0
#define PW_ARRAY_SIZE(x) (sizeof(x) / sizeof((x)[0]))
static std::string plan_bytes;
static bool present;
static int plan_result, calls;
HANDLE CreateFileW(const WCHAR*, int, int, void*, int, int, void*) { return 1; }
void ReadFile(HANDLE, char* out, unsigned, DWORD* got, void*) {
    std::memcpy(out, plan_bytes.data(), plan_bytes.size()); *got = plan_bytes.size();
}
void CloseHandle(HANDLE) {}
int MultiByteToWideChar(int, int, const char* in, int, WCHAR* out, unsigned size) {
    return std::mbstowcs(out, in, size) == std::size_t(-1) ? 0 : 1;
}
void DeleteFileW(const WCHAR* path) { assert(std::wstring(path) == L"credential"); present = false; }
void report_run(const char*, unsigned long, int, const char*, int, DWORD) {}
int start_plan_impl(const char*, unsigned long, const char*, int, const char*) {
    assert(present); ++calls; return plan_result;
}
''' + parser + wrapper + r'''
int main() {
    plan_bytes = "helper_credential=credential\n";
    for (int result : {0, 1, 3}) {
        plan_result = result; present = true;
        assert(start_plan("test", 12210, "", 1) == result);
        assert(!present);
    }
    present = true;
    assert(start_plan("test", 12210, "", 0) == plan_result && present);
    assert(start_plan("test", 42, "", 1) == plan_result && present);
    const int before = calls;
    plan_bytes.clear();
    assert(start_plan("test", 12210, "", 1) == 3 && calls == before);
}
''')

    # The native owner handles failure before steam-open starts, but keeps the
    # file while a started game is still running (e.g. return to Big Picture).
    cleanup = section(ui, 'void AfterPlay(', '  if (!outcome.started) ReleaseSteamHost();') + '}\n'
    run(work, 'bridge_credential', r'''
#include <cassert>
#include <string>
struct Shell {};
struct Game { unsigned app; };
struct LaunchOutcome { bool started, ended; };
namespace orbisdesk {
struct InstalledRecord {};
namespace rockstar {
bool present;
std::string TitleRoot(const std::string& root) { return root; }
bool RemoveTitleCredential(const std::string&, std::string*) { present = false; return true; }
}}
void note(const char*, ...) {}
''' + cleanup + r'''
int main() {
    Shell shell;
    orbisdesk::InstalledRecord record;
    for (unsigned app : {12210u, 42u}) {
        for (bool started : {false, true}) for (bool ended : {false, true}) {
            orbisdesk::rockstar::present = true;
            AfterPlay(shell, Game{app}, "game", record, {started, ended});
            assert(orbisdesk::rockstar::present == !(app == 12210 && (!started || ended)));
        }
    }
}
''')
