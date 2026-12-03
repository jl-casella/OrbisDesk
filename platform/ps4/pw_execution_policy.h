/* SPDX-License-Identifier: LGPL-2.1-or-later */
#include "pw_execution_mode.h"
#include <string.h>
static BOOL ps4_wow64_translator_selected(const WCHAR *exe)
{
    static const WCHAR sidecar[] = L"orbisdesk-wow64-cpu.txt";
    WCHAR path[MAX_PATH];
    const WCHAR *slash = wcsrchr(exe, '\\'), *forward = wcsrchr(exe, '/');
    SIZE_T length, sidecar_length = sizeof(sidecar) / sizeof(sidecar[0]) - 1;
    HANDLE file;
    char value[64];
    DWORD bytes = 0;

    if (forward && (!slash || forward > slash)) slash = forward;
    length = slash ? (SIZE_T)(slash + 1 - exe) : 0;
    if (length + sidecar_length >= sizeof(path) / sizeof(path[0])) return FALSE;
    memcpy(path, exe, length * sizeof(WCHAR));
    memcpy(path + length, sidecar, sizeof(sidecar));
    file = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                       NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
    if (file == INVALID_HANDLE_VALUE) return FALSE;
    BOOL ok = ReadFile(file, value, sizeof(value) - 1, &bytes, NULL);
    CloseHandle(file);
    if (!ok || !bytes) return FALSE;
    value[bytes] = 0;
    value[strcspn(value, "\r\n")] = 0;
    return !strcmp(value, "wowprospero.dll");
}

static enum pw_execution_mode ps4_execution_mode(const WCHAR *exe)
{
    WCHAR normalized[MAX_PATH],key[MAX_PATH+64],stored[MAX_PATH],value[32];DWORD bytes;
    const WCHAR *base=wcsrchr(exe,'\\'),*slash=wcsrchr(exe,'/');
    if(slash && (!base || slash>base))base=slash;
    base=base?base+1:exe;
    if(pw_execution_key(exe,normalized,key))
    {
        bytes=sizeof(stored);
        if(!RegGetValueW(HKEY_CURRENT_USER,key,L"ExecutablePath",RRF_RT_REG_SZ,NULL,stored,&bytes) && !wcsicmp(stored,normalized))
        {
            bytes=sizeof(value);
            if(!RegGetValueW(HKEY_CURRENT_USER,key,L"Mode",RRF_RT_REG_SZ,NULL,value,&bytes))return pw_execution_parse(value);
        }
    }
    if(wcslen(base)>MAX_PATH)return PW_EXEC_AUTO;
    swprintf(key,sizeof(key)/sizeof(*key),L"Software\\Wine\\AppDefaults\\%ls",base);
    bytes=sizeof(value);
    if(!RegGetValueW(HKEY_CURRENT_USER,key,L"OrbisExecutionMode",RRF_RT_REG_SZ,NULL,value,&bytes))return pw_execution_parse(value);
    /* Retire the old build-owned D3D11 test seed, even in preserved prefixes.
     * A new explicit execution-mode choice still takes precedence above. */
    if(pw_execution_retired_seed(base))return PW_EXEC_AUTO;
    bytes=sizeof(value);
    if(!RegGetValueW(HKEY_CURRENT_USER,key,L"OrbisRunsAlone",RRF_RT_REG_SZ,NULL,value,&bytes) &&
       (value[0]=='Y' || value[0]=='y'))return PW_EXEC_EXCLUSIVE;
    return PW_EXEC_AUTO;
}
static BOOL ps4_runs_alone(const WCHAR *exe)
{
    enum pw_execution_mode mode = ps4_execution_mode(exe);

    /* The 32-bit world shares one WoW64 backend. A title opting into the translator must
     * relaunch alone so the launcher can select wowprospero.dll for that title. */
    return mode == PW_EXEC_EXCLUSIVE || (mode == PW_EXEC_AUTO && ps4_wow64_translator_selected(exe));
}
