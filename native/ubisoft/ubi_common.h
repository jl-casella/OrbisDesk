/* SPDX-License-Identifier: GPL-3.0-or-later */
/* OrbisDesk's offline stand-ins for Ubisoft's launcher DLLs (ubiorbitapi_r2.dll, uplay_r1.dll): what both share.
 * Clean-room: written from the documented behaviour of the launcher's DLLs (docs/UBISOFT_STANDIN.md), no
 * Ubisoft code. They answer a game the account owns on Steam in place of Ubisoft Connect, without a network,
 * and keep its savegames on the console in the launcher's own .save format. */
#ifndef UBI_COMMON_H
#define UBI_COMMON_H
#include <windows.h>
#include <stdint.h>

/* one line to Z:\orbisdesk\ubisoft-standin.log ("PWUBI <dll> ..."), at most 1 MiB; never fails the caller */
void ubi_log(const char *format, ...) __attribute__((format(printf, 1, 2)));

/* the account names the stand-ins report: the Windows user, OrbisDesk's (no Ubisoft account exists) */
const char *ubi_user_name(void);
const char *ubi_account_id(void);

/* savegames: <APPDATA>\OrbisDesk\Ubisoft\savegames\<uplay id>\<slot>.save, the launcher's format:
 * uint32 header length (0x224 written; 0x204 and 0x404 read), uint32 0, [0x224 only: 32 opaque bytes],
 * the name (UTF-16LE, 256 chars; 512 for 0x404), then the game's bytes */
#define UBI_SAVE_HEADER 0x228u
#define UBI_SAVE_MAX 64

typedef struct ubi_save_entry {
    uint32_t id;
    uint32_t size;          /* payload bytes */
    WCHAR name[257];
} ubi_save_entry;

void ubi_save_set_game(uint32_t uplay_id);
uint32_t ubi_save_game(void);
/* fills up to max entries (ascending id), returns how many */
int ubi_save_list(ubi_save_entry *out, int max);

enum { UBI_SAVE_READ = 0, UBI_SAVE_WRITE = 1 };
enum { UBI_SAVE_OK = 0, UBI_SAVE_BAD_SLOT, UBI_SAVE_IN_USE, UBI_SAVE_MISSING, UBI_SAVE_IO };

/* opens a slot; *handle is >= 0 on UBI_SAVE_OK */
int ubi_save_open(uint32_t id, int mode, int *handle);
int ubi_save_is_mode(int handle, int mode);
/* reads at payload offset; *done = bytes read */
int ubi_save_read(int handle, uint32_t offset, void *buffer, uint32_t size, uint32_t *done);
/* appends; *done = bytes written */
int ubi_save_write(int handle, const void *buffer, uint32_t size, uint32_t *done);
int ubi_save_set_name(int handle, const WCHAR *name);
/* a writer's header is written and its file replaces <slot>.save */
int ubi_save_close(int handle);
int ubi_save_remove(uint32_t id);

#endif
