/* SPDX-License-Identifier: MIT */
/* The Steam layout of a program a launcher starts. Play keeps a game's Steam app and community layout under the EXE it
 * starts (native/steam/steam_layouts.inc.cpp). When that EXE is a launcher, the game it then starts has another name and
 * found neither (Prince of Persia: The Sands of Time, 07.97 run-0054: PrinceOfPersia.EXE, then POP.exe).
 *
 * <layouts>/<program's key>.from names the launcher's key. It is written at the program's start (native/hw_overlay.c)
 * when all of these hold:
 *   - the launcher is still running, whichever way it was started (desktop, Big Picture, tile), in the title or in a
 *     process of its own;
 *   - the program is in the launcher's folder or below it (not when the launcher is at a drive's root);
 *   - the launcher has an app or layout of its own, or was itself started by one that has (that one is named);
 *   - the program is no crash reporter, installer or other helper by its name or its folder below the launcher's.
 * Folder alone would join every tool beside a game; running alone would join whatever is opened next. The file keeps
 * the answer for KEY MAPPING with the game closed, and for the program started without its launcher.
 *
 * It only fills a gap (hw_layout_from): the program's own .app and .vdf come first, then those of a shared launcher's
 * EXE (issue 386), and only then the launcher's own files; nothing is followed further. "-" in place of a name: the
 * user cleared it on KEY MAPPING, and it stays so. The XInput mark is never inherited: it is each program's.
 * C and C++. */
#ifndef ORBISDESK_HW_LAYOUT_LINK_H
#define ORBISDESK_HW_LAYOUT_LINK_H

#include <unistd.h>
#include "hw_install_key.h"

static inline void hw_layout_lower(char *text)
{
    for (; *text; text++) if (*text >= 'A' && *text <= 'Z') *text = (char)(*text - 'A' + 'a');
}

/* "<dir>/<key, lower case><suffix>" */
static inline int hw_layout_path(const char *dir, const char *key, const char *suffix, char *out, size_t size)
{
    char lower[HW_INSTALL_KEY_MAX];
    if (!key[0] || snprintf(lower, sizeof(lower), "%s", key) >= (int)sizeof(lower)) return 0;
    hw_layout_lower(lower);
    return !strpbrk(lower, "/\\") && snprintf(out, size, "%s/%s%s", dir, lower, suffix) < (int)size;
}

/* the key has an app or a layout of its own */
static inline int hw_layout_own(const char *dir, const char *key)
{
    char path[512];
    return (hw_layout_path(dir, key, ".app", path, sizeof(path)) && !access(path, F_OK)) ||
           (hw_layout_path(dir, key, ".vdf", path, sizeof(path)) && !access(path, F_OK));
}

/* the .from file as it is: 1 with the launcher's key, lower case, in `out`, -1 when the user cleared it, 0 for none */
static inline int hw_layout_link(const char *dir, const char *key, char *out, size_t size)
{
    char path[512], line[HW_INSTALL_KEY_MAX + 2] = "";
    FILE *file;
    out[0] = 0;
    if (!hw_layout_path(dir, key, ".from", path, sizeof(path)) || !(file = fopen(path, "r"))) return 0;
    if (!fgets(line, sizeof(line), file)) line[0] = 0;
    fclose(file);
    line[strcspn(line, "\r\n")] = 0;
    if (!strcmp(line, "-")) return -1;
    if (!line[0] || strpbrk(line, "/\\") || strlen(line) >= size) return 0;
    snprintf(out, size, "%s", line);
    hw_layout_lower(out);
    return 1;
}

/* the launcher whose own files the program uses: 0 when it, or its shared launcher's EXE, has any */
static inline int hw_layout_from(const char *dir, const char *key, char *out, size_t size)
{
    char shared[HW_INSTALL_KEY_MAX];
    out[0] = 0;
    if (hw_layout_own(dir, key) || (hw_install_shared_of(key, shared, sizeof(shared)) && hw_layout_own(dir, shared))) return 0;
    return hw_layout_link(dir, key, out, size) > 0;
}

/* `below`: the program's path under the launcher's folder, lower case ("redist\vcredist_x86.exe") */
static inline int hw_layout_helper(const char *below)
{
    static const char *const words[] = {
        "crashhandler", "crash_handler", "crashreport", "crash_report", "crashpad", "crashsend", "crashdump", "crashupload",
        "crashmsg", "bugreport", "bugsplat", "bssndrpt", "errorreport", "senddmp", "setup", "install", "unins", "redist",
        "prereq", "oalinst", "directx", "dxwebsetup", "dotnet", "physx", "touchup", "cleanup", "update", "patcher",
        "config", "helper", "cefprocess", "subprocess", "easyanticheat", "battleye", "punkbuster"};
    for (size_t i = 0; i < sizeof(words) / sizeof(words[0]); i++)
        if (strstr(below, words[i])) return 1;
    return 0;
}

/* `program` starts while `launcher` runs (both by their Windows paths): 1 when `program` now uses the launcher's files,
 * whose key goes to `from`; `written` when that is new */
static inline int hw_layout_link_note(const char *dir, const char *program, const char *launcher, char *from, size_t size,
                                      int *written)
{
    char mine[512], theirs[512], below[600], key[HW_INSTALL_KEY_MAX], now[HW_INSTALL_KEY_MAX], path[512];
    const char *base = hw_install_base(program), *starter = hw_install_base(launcher);
    size_t length;
    int state, ok;
    FILE *file;
    *written = 0;
    if (!hw_install_absolute(program) || !hw_install_absolute(launcher) || hw_install_same(program, launcher) ||
        !hw_install_folder(program, base, mine, sizeof(mine)) || !hw_install_folder(launcher, starter, theirs, sizeof(theirs)))
        return 0;
    length = strlen(theirs);
    if (length < 4 || strncmp(mine, theirs, length) || (mine[length] && mine[length] != '\\') || hw_install_ignored(mine))
        return 0;
    snprintf(below, sizeof(below), "%s\\%s", mine + length, base);
    hw_layout_lower(below);
    if (hw_layout_helper(below)) return 0;
    hw_install_key(program, key, sizeof(key));
    hw_install_key(launcher, from, size);
    hw_layout_lower(from);
    if (hw_layout_own(dir, key)) return 0;
    if (!hw_layout_own(dir, from)) {
        char first[HW_INSTALL_KEY_MAX];
        if (hw_layout_link(dir, from, first, sizeof(first)) <= 0 || !hw_layout_own(dir, first)) return 0;
        snprintf(from, size, "%s", first);
    }
    if (!strcasecmp(from, key)) return 0;
    state = hw_layout_link(dir, key, now, sizeof(now));
    if (state < 0) return 0;
    if (state > 0 && !strcasecmp(now, from)) return 1;
    if (!hw_layout_path(dir, key, ".from", path, sizeof(path)) || !(file = fopen(path, "w"))) return 0;
    ok = fprintf(file, "%s\n", from) > 0;
    if (fclose(file)) ok = 0;
    return *written = ok;
}

#endif
