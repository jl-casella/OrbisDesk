/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Host check of OrbisDesk's ubiorbitapi_r2.dll stand-in (native/ubisoft/orbit_r2.c), as AC2 uses it: names
 * resolved with GetProcAddress, listeners as objects whose vtable slot 0 is a __thiscall callback.
 * Built 32-bit with mingw and run under Wine by tools/test-ubisoft-standin.py; prints "OK" on success. */
#include <windows.h>
#include <stdio.h>
#include <string.h>

#define THISCALL __attribute__((thiscall))
typedef unsigned int uint;
static int failures;
#define CHECK(c) do { if (!(c)) { printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #c); failures++; } } while (0)

typedef struct listener { void **vtbl; int calls; uint request, error, value, count; void *object; char text[64];
                          WCHAR name[64]; uint ids[8]; uint sizes[8]; } listener;

static void THISCALL on_login(listener *self, uint request, const char *user, const WCHAR *password, const char *cdkey)
{
    self->calls++;
    self->request = request;
    snprintf(self->text, sizeof(self->text), "%s|%d|%s", user ? user : "(null)", password ? (int)wcslen(password) : -1,
             cdkey ? cdkey : "(null)");
}
static void THISCALL on_object(listener *self, uint request, uint error, void *object)
{ self->calls++; self->request = request; self->error = error; self->object = object; }
static void THISCALL on_status(listener *self, uint request, uint value)
{ self->calls++; self->request = request; self->value = value; }
static void THISCALL on_server(listener *self, uint request, void *pipe)
{ self->calls++; self->request = request; self->object = pipe; }

typedef const WCHAR *(__cdecl *name_fn)(void *);
typedef uint (__cdecl *uint_fn)(void *);
static name_fn info_name;
static uint_fn info_id, info_size;

static void THISCALL on_list(listener *self, uint request, void *array, uint count)
{
    self->calls++;
    self->request = request;
    self->count = count;
    for (uint i = 0; i < count && i < 8; i++) {
        void *element = (char *)array + 4 * i;   /* AC2 steps the SavegameInfo array by 4 bytes */
        self->ids[i] = info_id(element);
        self->sizes[i] = info_size(element);
        if (!i) wcsncpy(self->name, info_name(element), 63);
    }
}

static void *login_vtbl[] = {(void *)on_login}, *object_vtbl[] = {(void *)on_object},
            *status_vtbl[] = {(void *)on_status}, *server_vtbl[] = {(void *)on_server}, *list_vtbl[] = {(void *)on_list};

#define GET(type, name) __typeof__(type) name = (__typeof__(type))(void *)GetProcAddress(dll, #name); CHECK(name != NULL)

int main(int argc, char **argv)
{
    HMODULE dll = LoadLibraryA(argc > 1 ? argv[1] : "ubiorbitapi_r2.dll");
    if (!dll) { printf("FAIL load %lu\n", GetLastError()); return 1; }
    GET(void *(__cdecl *)(void), MgOrbitdllGetSession);
    GET(void *(__cdecl *)(void), MgOrbitdllGetFakeSession);
    GET(int (__cdecl *)(void *, uint, uint, const char *, const char *), MgOrbitdllStartLauncher);
    GET(uint (__cdecl *)(void *), MgOrbitdllGetRequestUniqueId);
    GET(void (__cdecl *)(void *), MgOrbitdllUpdate);
    GET(void (__cdecl *)(void *, uint, void *), MgOrbitdllGetLoginDetails);
    GET(void (__cdecl *)(void *, uint, void *, uint, uint), MgOrbitdllGetOrbitServer);
    GET(const WCHAR *(__cdecl *)(void *, const WCHAR *, const char *), MgOrbitdllGetLocText);
    GET(void (__cdecl *)(void *, uint, void *, uint), MgOrbitdllGetSavegameList);
    GET(void (__cdecl *)(void *, uint, void *, uint, uint), MgOrbitdllGetSavegameReader);
    GET(void (__cdecl *)(void *, uint, void *, uint, uint, int), MgOrbitdllGetSavegameWriter);
    GET(void (__cdecl *)(void *, uint, void *, uint, uint), MgOrbitdllRemoveSavegame);
    GET(void (__cdecl *)(void *, uint, void *, uint, void *, uint), MgOrbitdllSaveGameReaderRead);
    GET(void (__cdecl *)(void *), MgOrbitdllSaveGameReaderClose);
    GET(void (__cdecl *)(void *, uint, void *, void *, uint), MgOrbitdllSaveGameWriterWrite);
    GET(int (__cdecl *)(void *, WCHAR *), MgOrbitdllSaveGameWriterSetName);
    GET(void (__cdecl *)(void *, int), MgOrbitdllSaveGameWriterClose);
    info_name = (name_fn)GetProcAddress(dll, "MgOrbitdllSaveGameInfoGetName");
    info_id = (uint_fn)GetProcAddress(dll, "MgOrbitdllSaveGameInfoGetSavegameId");
    info_size = (uint_fn)GetProcAddress(dll, "MgOrbitdllSaveGameInfoGetSize");
    CHECK(info_name && info_id && info_size);
    if (failures) return 1;

    /* a private save folder for this run */
    char appdata[MAX_PATH];
    snprintf(appdata, sizeof(appdata), "%s\\orbit-test-%lu", getenv("TEMP") ? getenv("TEMP") : "C:\\", GetCurrentProcessId());
    CreateDirectoryA(appdata, NULL);
    SetEnvironmentVariableA("APPDATA", appdata);

    void *s = MgOrbitdllGetSession();
    CHECK(s != NULL);
    CHECK(MgOrbitdllGetFakeSession() == NULL);
    CHECK(MgOrbitdllStartLauncher(s, 4, 0, "es-ES", "") == 0);   /* false: attached, keep running */
    CHECK(MgOrbitdllGetRequestUniqueId(s) == 2);   /* Init took 1, as in the launcher's DLL */
    CHECK(MgOrbitdllGetLocText(s, L"OrbitApi.StartGameAlertText", "en-US")[0] == 0);

    listener login = {login_vtbl};
    MgOrbitdllGetLoginDetails(s, 7, &login);
    CHECK(login.calls == 0);   /* delivered by Update, not at once */
    MgOrbitdllUpdate(s);
    CHECK(login.calls == 1 && login.request == 7);
    CHECK(strstr(login.text, "|0|") != NULL);   /* empty password, empty cd key */

    listener server = {server_vtbl};
    MgOrbitdllGetOrbitServer(s, 8, &server, 0, 1);
    CHECK(server.calls == 1 && server.object == INVALID_HANDLE_VALUE);

    /* Subservice 7 must deliver a real connected server endpoint from Update,
     * without interfering with the save operations checked below. */
    listener offline_server = {server_vtbl};
    MgOrbitdllGetOrbitServer(s, 100, &offline_server, 4, 7);
    CHECK(offline_server.calls == 0);
    MgOrbitdllUpdate(s);
    CHECK(offline_server.calls == 1 && offline_server.object != INVALID_HANDLE_VALUE);
    DWORD pipe_mode=0;
    CHECK(GetNamedPipeInfo((HANDLE)offline_server.object,&pipe_mode,NULL,NULL,NULL));
    CHECK((pipe_mode&PIPE_SERVER_END)==PIPE_SERVER_END);

    /* missing save: failure at once with 3 and no reader */
    listener reader = {object_vtbl};
    MgOrbitdllGetSavegameReader(s, 9, &reader, 4, 2);
    CHECK(reader.calls == 1 && reader.error == 3 && reader.object == NULL);

    /* write slot 2 */
    listener writer = {object_vtbl};
    MgOrbitdllGetSavegameWriter(s, 10, &writer, 4, 2, 1);
    CHECK(writer.calls == 0);
    MgOrbitdllUpdate(s);
    CHECK(writer.calls == 1 && writer.error == 0 && writer.object != NULL);
    /* the same slot cannot be opened twice */
    listener again = {object_vtbl};
    MgOrbitdllGetSavegameWriter(s, 11, &again, 4, 2, 1);
    CHECK(again.calls == 1 && again.error == 3);
    static char payload[3000];
    for (int i = 0; i < (int)sizeof(payload); i++) payload[i] = (char)(i * 7);
    listener wrote = {status_vtbl};
    MgOrbitdllSaveGameWriterWrite(writer.object, 12, &wrote, payload, sizeof(payload));
    MgOrbitdllUpdate(s);
    CHECK(wrote.calls == 1 && wrote.value == sizeof(payload));
    CHECK(MgOrbitdllSaveGameWriterSetName(writer.object, L"Ezio - Florencia") == 1);
    MgOrbitdllSaveGameWriterClose(writer.object, 1);

    /* list: one save, its id, name and payload size */
    listener list = {list_vtbl};
    MgOrbitdllGetSavegameList(s, 13, &list, 4);
    MgOrbitdllUpdate(s);
    CHECK(list.calls == 1 && list.count == 1 && list.ids[0] == 2 && list.sizes[0] == sizeof(payload));
    CHECK(!wcscmp(list.name, L"Ezio - Florencia"));

    /* read it back at an offset */
    listener reader2 = {object_vtbl};
    MgOrbitdllGetSavegameReader(s, 14, &reader2, 4, 2);
    MgOrbitdllUpdate(s);
    CHECK(reader2.calls == 1 && reader2.error == 0 && reader2.object != NULL);
    static char back[1000];
    listener read = {status_vtbl};
    MgOrbitdllSaveGameReaderRead(reader2.object, 15, &read, 1000, back, sizeof(back));
    MgOrbitdllUpdate(s);
    CHECK(read.calls == 1 && read.value == sizeof(back) && !memcmp(back, payload + 1000, sizeof(back)));
    MgOrbitdllSaveGameReaderClose(reader2.object);

    /* file format: the launcher's 0x224 header */
    char path[MAX_PATH];
    snprintf(path, sizeof(path), "%s\\OrbisDesk\\Ubisoft\\savegames\\4\\2.save", appdata);
    FILE *f = fopen(path, "rb");
    CHECK(f != NULL);
    if (f) {
        unsigned int head[2] = {0};
        CHECK(fread(head, 4, 2, f) == 2 && head[0] == 0x224 && head[1] == 0);
        fseek(f, 0, SEEK_END);
        CHECK(ftell(f) == 0x228 + (long)sizeof(payload));
        fclose(f);
    }

    /* remove, then it is gone */
    listener removed = {status_vtbl};
    MgOrbitdllRemoveSavegame(s, 16, &removed, 4, 2);
    MgOrbitdllUpdate(s);
    CHECK(removed.calls == 1 && removed.value == 0);
    listener removed2 = {status_vtbl};
    MgOrbitdllRemoveSavegame(s, 17, &removed2, 4, 2);
    CHECK(removed2.calls == 1 && removed2.value == 3);
    listener empty = {list_vtbl};
    MgOrbitdllGetSavegameList(s, 18, &empty, 4);
    MgOrbitdllUpdate(s);
    CHECK(empty.calls == 1 && empty.count == 0);

    CHECK(offline_server.calls == 1);
    CHECK(CloseHandle((HANDLE)offline_server.object));
    MgOrbitdllUpdate(s);
    CHECK(MgOrbitdllStartLauncher(s, 5, 0, "en-US", "") == 0);
    listener other_server = {server_vtbl};
    MgOrbitdllGetOrbitServer(s, 42, &other_server, 5, 7);
    CHECK(other_server.calls == 1 && other_server.object == INVALID_HANDLE_VALUE);

    printf(failures ? "FAILED %d\n" : "OK\n", failures);
    return failures != 0;
}
