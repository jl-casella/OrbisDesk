/* SPDX-License-Identifier: GPL-3.0-or-later */
/* What OrbisDesk's two Ubisoft stand-ins share: the log, the account names and the savegame files. */
#include "ubi_common.h"
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include <wchar.h>

extern const char ubi_dll_name[];   /* each DLL names itself in the log */

static CRITICAL_SECTION lock;
static LONG lock_ready;

static void enter(void)
{
    if (InterlockedCompareExchange(&lock_ready, 1, 0) == 0) {
        InitializeCriticalSection(&lock);
        InterlockedExchange(&lock_ready, 2);
    }
    while (lock_ready != 2) Sleep(0);
    EnterCriticalSection(&lock);
}

static void leave(void) { LeaveCriticalSection(&lock); }

void ubi_log(const char *format, ...)
{
    char line[768];
    int n = snprintf(line, sizeof(line), "PWUBI %s ", ubi_dll_name);
    va_list args;
    va_start(args, format);
    if (n > 0 && n < (int)sizeof(line)) n += vsnprintf(line + n, sizeof(line) - n, format, args);
    va_end(args);
    if (n < 0) return;
    if (n > (int)sizeof(line) - 2) n = (int)sizeof(line) - 2;
    line[n++] = '\n';
    const DWORD saved = GetLastError();
    HANDLE file = CreateFileA("Z:\\orbisdesk\\ubisoft-standin.log", FILE_APPEND_DATA, FILE_SHARE_READ | FILE_SHARE_WRITE,
                              NULL, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    if (file != INVALID_HANDLE_VALUE) {
        LARGE_INTEGER size;
        DWORD written;
        if (GetFileSizeEx(file, &size) && size.QuadPart < (1 << 20)) WriteFile(file, line, (DWORD)n, &written, NULL);
        CloseHandle(file);
    }
    SetLastError(saved);
}

const char *ubi_user_name(void)
{
    static char name[64];
    if (!name[0]) {
        DWORD n = GetEnvironmentVariableA("USERNAME", name, sizeof(name));
        if (!n || n >= sizeof(name)) strcpy(name, "orbis");
    }
    return name;
}

const char *ubi_account_id(void)
{
    /* a fixed, well-formed id: there is no Ubisoft account behind it */
    return "0f0b15de-0000-4000-8000-0000000000de";
}

/* ---- savegames ---- */

typedef struct save_handle {
    int used, mode;
    uint32_t id, data_offset;
    HANDLE file;
    WCHAR final_path[MAX_PATH], temp_path[MAX_PATH];
    unsigned char opaque[32];
    WCHAR name[257];
} save_handle;

static save_handle handles[16];
static uint32_t game_id;

void ubi_save_set_game(uint32_t uplay_id) { game_id = uplay_id; }
uint32_t ubi_save_game(void) { return game_id; }

static int save_dir(WCHAR *out, size_t chars, int create)
{
    WCHAR base[MAX_PATH];
    DWORD n = GetEnvironmentVariableW(L"APPDATA", base, MAX_PATH);
    if (!n || n >= MAX_PATH) wcscpy(base, L"C:\\users\\orbis\\AppData\\Roaming");
    if (_snwprintf(out, chars, L"%ls\\OrbisDesk\\Ubisoft\\savegames\\%u", base, game_id) < 0) return 0;
    out[chars - 1] = 0;
    if (create) {
        for (WCHAR *p = out + 3; *p; p++) {
            if (*p != L'\\') continue;
            *p = 0;
            CreateDirectoryW(out, NULL);
            *p = L'\\';
        }
        CreateDirectoryW(out, NULL);
    }
    return 1;
}

static int slot_path(uint32_t id, const WCHAR *suffix, WCHAR *out, int create)
{
    WCHAR dir[MAX_PATH];
    if (!save_dir(dir, MAX_PATH, create)) return 0;
    if (_snwprintf(out, MAX_PATH, L"%ls\\%u.save%ls", dir, id, suffix) < 0) return 0;
    out[MAX_PATH - 1] = 0;
    return 1;
}

static int read_all(HANDLE file, void *buffer, DWORD size)
{
    DWORD done = 0;
    return ReadFile(file, buffer, size, &done, NULL) && done == size;
}

/* header of an open file: payload offset, name and the 0x224 form's opaque block */
static int read_header(HANDLE file, uint32_t *offset, WCHAR *name, unsigned char *opaque)
{
    uint32_t head[2];
    LARGE_INTEGER zero = {0};
    if (!SetFilePointerEx(file, zero, NULL, FILE_BEGIN) || !read_all(file, head, sizeof(head))) return 0;
    if (head[1] != 0 || (head[0] != 0x204 && head[0] != 0x224 && head[0] != 0x404)) return 0;
    unsigned char block[32] = {0};
    if (head[0] == 0x224 && !read_all(file, block, sizeof(block))) return 0;
    WCHAR text[512];
    const DWORD chars = head[0] == 0x404 ? 512 : 256;
    if (!read_all(file, text, chars * sizeof(WCHAR))) return 0;
    if (name) {
        wcsncpy(name, text, 256);
        name[256] = 0;
    }
    if (opaque) memcpy(opaque, block, sizeof(block));
    *offset = head[0] + 4;
    return 1;
}

int ubi_save_list(ubi_save_entry *out, int max)
{
    WCHAR dir[MAX_PATH], pattern[MAX_PATH];
    int count = 0;
    enter();
    if (save_dir(dir, MAX_PATH, 0) && _snwprintf(pattern, MAX_PATH, L"%ls\\*.save", dir) > 0) {
        WIN32_FIND_DATAW found;
        HANDLE find = FindFirstFileW(pattern, &found);
        if (find != INVALID_HANDLE_VALUE) {
            do {
                if (found.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) continue;
                const size_t length = wcslen(found.cFileName);
                if (length < 6 || _wcsicmp(found.cFileName + length - 5, L".save")) continue;
                WCHAR *end = NULL;
                const unsigned long id = wcstoul(found.cFileName, &end, 10);
                if (!id || end != found.cFileName + length - 5) continue;
                WCHAR path[MAX_PATH];
                if (!slot_path((uint32_t)id, L"", path, 0)) continue;
                HANDLE file = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, 0, NULL);
                if (file == INVALID_HANDLE_VALUE) continue;
                ubi_save_entry entry = {0};
                uint32_t offset = 0;
                LARGE_INTEGER size;
                if (read_header(file, &offset, entry.name, NULL) && GetFileSizeEx(file, &size) && size.QuadPart > offset &&
                    count < max) {
                    entry.id = (uint32_t)id;
                    entry.size = (uint32_t)(size.QuadPart - offset);
                    int at = count++;
                    while (at > 0 && out[at - 1].id > entry.id) {
                        out[at] = out[at - 1];
                        at--;
                    }
                    out[at] = entry;
                }
                CloseHandle(file);
            } while (FindNextFileW(find, &found));
            FindClose(find);
        }
    }
    leave();
    return count;
}

static int open_slot(uint32_t id)
{
    for (int i = 0; i < (int)(sizeof(handles) / sizeof(handles[0])); i++)
        if (handles[i].used && handles[i].id == id) return 1;
    return 0;
}

int ubi_save_open(uint32_t id, int mode, int *handle)
{
    int result = UBI_SAVE_IO;
    *handle = -1;
    if (!id || (mode != UBI_SAVE_READ && mode != UBI_SAVE_WRITE)) return UBI_SAVE_BAD_SLOT;
    enter();
    int slot = -1;
    for (int i = 0; i < (int)(sizeof(handles) / sizeof(handles[0])) && slot < 0; i++)
        if (!handles[i].used) slot = i;
    save_handle *h = slot >= 0 ? &handles[slot] : NULL;
    if (open_slot(id)) result = UBI_SAVE_IN_USE;
    else if (!h) result = UBI_SAVE_IO;
    else {
        memset(h, 0, sizeof(*h));
        h->id = id;
        h->mode = mode;
        wcscpy(h->name, L"Unnamed");
        if (!slot_path(id, L"", h->final_path, mode == UBI_SAVE_WRITE)) {
            result = UBI_SAVE_IO;
        } else if (mode == UBI_SAVE_READ) {
            h->file = CreateFileW(h->final_path, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, 0, NULL);
            if (h->file == INVALID_HANDLE_VALUE)
                result = GetLastError() == ERROR_FILE_NOT_FOUND || GetLastError() == ERROR_PATH_NOT_FOUND
                             ? UBI_SAVE_MISSING : UBI_SAVE_IO;
            else if (!read_header(h->file, &h->data_offset, h->name, NULL)) {
                CloseHandle(h->file);
                result = UBI_SAVE_IO;
            } else result = UBI_SAVE_OK;
        } else {
            /* a rewrite keeps the slot's opaque block, as the launcher's DLL does */
            HANDLE old = CreateFileW(h->final_path, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, 0, NULL);
            if (old != INVALID_HANDLE_VALUE) {
                uint32_t offset;
                WCHAR name[257];
                if (!read_header(old, &offset, name, h->opaque)) memset(h->opaque, 0, sizeof(h->opaque));
                CloseHandle(old);
            }
            if (slot_path(id, L".tmp", h->temp_path, 1)) {
                h->file = CreateFileW(h->temp_path, GENERIC_READ | GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, 0, NULL);
                LARGE_INTEGER at;
                at.QuadPart = UBI_SAVE_HEADER;
                if (h->file == INVALID_HANDLE_VALUE) result = UBI_SAVE_IO;
                else if (!SetFilePointerEx(h->file, at, NULL, FILE_BEGIN) || !SetEndOfFile(h->file)) {
                    CloseHandle(h->file);
                    DeleteFileW(h->temp_path);
                    result = UBI_SAVE_IO;
                } else {
                    h->data_offset = UBI_SAVE_HEADER;
                    result = UBI_SAVE_OK;
                }
            }
        }
        if (result == UBI_SAVE_OK) {
            h->used = 1;
            *handle = slot;
        }
    }
    leave();
    ubi_log("save open game=%u slot=%u mode=%d result=%d handle=%d", game_id, id, mode, result, *handle);
    return result;
}

static save_handle *get(int handle)
{
    if (handle < 0 || handle >= (int)(sizeof(handles) / sizeof(handles[0])) || !handles[handle].used) return NULL;
    return &handles[handle];
}

int ubi_save_is_mode(int handle, int mode)
{
    enter();
    save_handle *h = get(handle);
    const int is = h && h->mode == mode;
    leave();
    return is;
}

int ubi_save_read(int handle, uint32_t offset, void *buffer, uint32_t size, uint32_t *done)
{
    int result = UBI_SAVE_IO;
    *done = 0;
    enter();
    save_handle *h = get(handle);
    if (!h) result = UBI_SAVE_BAD_SLOT;
    else if (h->mode != UBI_SAVE_READ) result = UBI_SAVE_IN_USE;
    else {
        LARGE_INTEGER at;
        at.QuadPart = (LONGLONG)h->data_offset + offset;
        DWORD got = 0;
        if (SetFilePointerEx(h->file, at, NULL, FILE_BEGIN) && ReadFile(h->file, buffer, size, &got, NULL)) {
            *done = got;
            result = UBI_SAVE_OK;
        }
    }
    leave();
    return result;
}

int ubi_save_write(int handle, const void *buffer, uint32_t size, uint32_t *done)
{
    int result = UBI_SAVE_IO;
    *done = 0;
    enter();
    save_handle *h = get(handle);
    if (!h) result = UBI_SAVE_BAD_SLOT;
    else if (h->mode != UBI_SAVE_WRITE) result = UBI_SAVE_IN_USE;
    else {
        DWORD put = 0;
        if (WriteFile(h->file, buffer, size, &put, NULL) && put == size) {
            *done = put;
            result = UBI_SAVE_OK;
        }
    }
    leave();
    return result;
}

int ubi_save_set_name(int handle, const WCHAR *name)
{
    int result = UBI_SAVE_BAD_SLOT;
    enter();
    save_handle *h = get(handle);
    if (h && h->mode == UBI_SAVE_WRITE && name && wcslen(name) <= 255) {
        wcscpy(h->name, name);
        result = UBI_SAVE_OK;
    }
    leave();
    return result;
}

int ubi_save_close(int handle)
{
    int result = UBI_SAVE_OK;
    enter();
    save_handle *h = get(handle);
    if (!h) result = UBI_SAVE_BAD_SLOT;
    else if (h->mode == UBI_SAVE_READ) CloseHandle(h->file);
    else {
        unsigned char header[UBI_SAVE_HEADER] = {0};
        const uint32_t head[2] = {0x224, 0};
        memcpy(header, head, sizeof(head));
        memcpy(header + 8, h->opaque, sizeof(h->opaque));
        memcpy(header + 40, h->name, wcslen(h->name) * sizeof(WCHAR));
        LARGE_INTEGER zero = {0};
        DWORD put = 0;
        if (!SetFilePointerEx(h->file, zero, NULL, FILE_BEGIN) || !WriteFile(h->file, header, sizeof(header), &put, NULL) ||
            put != sizeof(header) || !FlushFileBuffers(h->file))
            result = UBI_SAVE_IO;
        CloseHandle(h->file);
        if (result == UBI_SAVE_OK &&
            !MoveFileExW(h->temp_path, h->final_path, MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH))
            result = UBI_SAVE_IO;
        if (result != UBI_SAVE_OK) DeleteFileW(h->temp_path);
    }
    if (h) {
        ubi_log("save close game=%u slot=%u mode=%d result=%d", game_id, h->id, h->mode, result);
        memset(h, 0, sizeof(*h));
    }
    leave();
    return result;
}

int ubi_save_remove(uint32_t id)
{
    int result;
    WCHAR path[MAX_PATH];
    enter();
    if (!id) result = UBI_SAVE_BAD_SLOT;
    else if (open_slot(id)) result = UBI_SAVE_IN_USE;
    else if (!slot_path(id, L"", path, 0)) result = UBI_SAVE_IO;
    else if (DeleteFileW(path)) result = UBI_SAVE_OK;
    else result = GetLastError() == ERROR_FILE_NOT_FOUND || GetLastError() == ERROR_PATH_NOT_FOUND ? UBI_SAVE_MISSING
                                                                                                     : UBI_SAVE_IO;
    leave();
    ubi_log("save remove game=%u slot=%u result=%d", game_id, id, result);
    return result;
}
