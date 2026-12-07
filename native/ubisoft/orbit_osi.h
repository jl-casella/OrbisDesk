/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Local, in-title OSI transport for AC2. The game owns an OVERLAPPED server
 * endpoint; this DLL owns its client peer and pumps it from Orbit Update.
 * No worker, socket, remote service, success event or fake handle is used.
 * Application operations not implemented here stay explicitly unsupported.
 * No application replies or successful operations are fabricated. */
#ifndef ORBIT_OSI_H
#define ORBIT_OSI_H
#include <stdio.h>
#include <wchar.h>
#include "orbit_osi_frame.h"
typedef struct osi_service {
    HANDLE peer;
    osi_frames decoder;
} osi_service;
static osi_service osi = {.peer = INVALID_HANDLE_VALUE};
static LONG osi_busy;
static DWORD osi_serial;

static void osi_close(void)
{
    if (osi.peer != INVALID_HANDLE_VALUE) CloseHandle(osi.peer);
    osi.peer = INVALID_HANDLE_VALUE;
}
static void osi_stop(void)
{
    if (InterlockedCompareExchange(&osi_busy, 1, 0)) return;
    osi_close();
    InterlockedExchange(&osi_busy, 0);
}
static int osi_receive(void *unused, uint16_t id, unsigned char flags, const unsigned char *body, size_t length)
{
    (void)unused; (void)id; (void)flags; (void)body; (void)length;
    /* No application semantics have yet been validated. Keep the real
     * connection, but never answer a request with a fabricated success.
     * Only validate and consume the frame, without recording its payload. */
    return 1;
}
static HANDLE osi_open(void)
{
    HANDLE game = INVALID_HANDLE_VALUE, peer = INVALID_HANDLE_VALUE, event = NULL;
    if (InterlockedCompareExchange(&osi_busy, 1, 0)) { SetLastError(ERROR_BUSY); return game; }
    if (osi.peer != INVALID_HANDLE_VALUE) {
        DWORD available;
        if (PeekNamedPipe(osi.peer, NULL, 0, NULL, &available, NULL)) {
            InterlockedExchange(&osi_busy, 0); SetLastError(ERROR_PIPE_BUSY); return game;
        }
        osi_close();
    }
    WCHAR name[160];
    const DWORD serial = ++osi_serial;
    _snwprintf(name, 160, L"\\\\.\\pipe\\orbisdesk-osi-%lu-%lu-%lu-%lu", GetCurrentProcessId(),
               GetCurrentThreadId(), GetTickCount(), serial);
    name[159] = 0;
    game = CreateNamedPipeW(name, PIPE_ACCESS_DUPLEX | FILE_FLAG_OVERLAPPED,
                           PIPE_TYPE_BYTE | PIPE_READMODE_BYTE | PIPE_WAIT | PIPE_REJECT_REMOTE_CLIENTS,
                           1, 65536, 65536, 0, NULL);
    if (game == INVALID_HANDLE_VALUE) goto failed;
    peer = CreateFileW(name, GENERIC_READ | GENERIC_WRITE, 0, NULL, OPEN_EXISTING, 0, NULL);
    if (peer == INVALID_HANDLE_VALUE) goto failed;
    event = CreateEventW(NULL, TRUE, FALSE, NULL);
    if (!event) goto failed;
    OVERLAPPED ov = {0}; ov.hEvent = event;
    if (!ConnectNamedPipe(game, &ov)) {
        const DWORD error = GetLastError();
        if (error != ERROR_PIPE_CONNECTED) {
            if (error == ERROR_IO_PENDING) {
                DWORD ignored;
                CancelIo(game); /* connect was issued by this thread */
                GetOverlappedResult(game, &ov, &ignored, TRUE);
            }
            SetLastError(error); goto failed;
        }
    }
    CloseHandle(event); event = NULL;
    memset(&osi.decoder, 0, sizeof(osi.decoder));
    osi.peer = peer;
    InterlockedExchange(&osi_busy, 0);
    return game;
failed: {
        const DWORD error = GetLastError();
        if (event) CloseHandle(event);
        if (peer != INVALID_HANDLE_VALUE) CloseHandle(peer);
        if (game != INVALID_HANDLE_VALUE) CloseHandle(game);
        InterlockedExchange(&osi_busy, 0);
        SetLastError(error);
        ubi_log("OSI connection failed error=%lu", error);
        return INVALID_HANDLE_VALUE;
    }
}
static void osi_tick(void)
{
    if (InterlockedCompareExchange(&osi_busy, 1, 0)) return;
    if (osi.peer != INVALID_HANDLE_VALUE) {
        BYTE bytes[4096];
        for (unsigned chunk = 0; chunk < 16; chunk++) {
            DWORD available = 0, got = 0;
            if (!PeekNamedPipe(osi.peer, NULL, 0, NULL, &available, NULL)) {
                osi_close(); break;
            }
            if (!available) break;
            if (available > sizeof(bytes)) available = sizeof(bytes);
            if (!ReadFile(osi.peer, bytes, available, &got, NULL) || !got) { osi_close(); break; }
            if (!osi_feed(&osi.decoder, bytes, got, osi_receive, NULL)) {
                ubi_log("OSI malformed_frame=1 closed=1"); osi_close(); break;
            }
        }
    }
    InterlockedExchange(&osi_busy, 0);
}
#endif
