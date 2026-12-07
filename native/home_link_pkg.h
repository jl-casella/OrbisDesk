/* SPDX-License-Identifier: LGPL-3.0-or-later */
/* A PS4 Home tile's package, made on the console (docs/HOME_TILES.md): a fake PKG ("fpkg") of volume type
 * pkg_ps4_app, the same one OpenOrbis' PkgTool (LibOrbisPkg) makes from the gp4 of tools/orbis_package.py.
 * Derived from LibOrbisPkg (maxton, LGPL-3.0), commit 643477263b2644e0803e0f58b8726ea4e3f3b7d4; see
 * home_link_pkg.c for the files it ports.
 *
 * The package is built in memory (a few MB more than the files) and written to out_path.tmp, then renamed to
 * out_path. There is no global state: calls from several threads are safe. */
#ifndef HOME_LINK_PKG_H
#define HOME_LINK_PKG_H

#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

/* One file of the package. path is its place in the package, relative and with '/' between folders
 * ("eboot.bin", "sce_sys/icon0.png"): letters, digits, '.', '_' and '-' only. Files in sce_sys whose names
 * are package entries (icon0.png, pic0.png, pic1.png, icon0.dds, pic0.dds, pic1.dds, snd0.at9, ...) become
 * entries, as PkgTool does; the rest go in the package's file system. sce_sys/param.sfo and sce_sys/keystone
 * are made by hlp_build and may not be given. data is only read, and only during the call. */
struct hlp_file
{
    const char *path;
    const void *data;
    size_t size;
};

struct hlp_params
{
    const char *content_id;     /* 36 characters, e.g. IV0000-ORBL00042_00-ORBISDESKLK00042 */
    const char *title_id;       /* 9 characters, e.g. ORBL00042 */
    const char *title;          /* the Home screen's name: UTF-8, at most 127 bytes */
    const char *version;        /* APP_VER and VERSION, e.g. "01.00" (at most 7 characters) */
    const char *passcode;       /* 32 characters; NULL for 32 '0', as tools/orbis_package.py's gp4 */
    /* The time of every file in the file systems, in UTC (the gp4's volume_ts, which PkgTool reads in the PC's
     * time zone), and the day of PUBTOOLINFO's c_date (PkgTool's build day in UTC; tools/orbis_package.py's gp4
     * has no c_date, so there is no c_time, nor here). */
    unsigned date_yyyymmdd;     /* e.g. 20261201 */
    unsigned time_hhmmss;       /* e.g. 64114 for 06:41:14 */
    const unsigned char *seed;  /* 16 bytes, the outer file system's seed; NULL for zeros, as PkgTool */
    const char *const *dirs;    /* extra folders, e.g. "assets/audio" (a file's folders need not be listed) */
    size_t dir_count;
};

/* Writes the package to out_path. Returns 0, or nonzero with a short reason in why (when why_size > 0). */
int hlp_build( const struct hlp_params *params, const struct hlp_file *files, size_t count, const char *out_path,
               char *why, size_t why_size );

#ifdef __cplusplus
}
#endif

#endif
