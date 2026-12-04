/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Exercise byte framing and actual OVERLAPPED named-pipe server handles. */
#include <windows.h>
#include <stdio.h>
#include <stdarg.h>
#include <stdlib.h>
#include <string.h>
#include "ubi_common.h"
#include "orbit_osi.h"
static int failures;
#define CHECK(c) do { if (!(c)) { printf("FAIL %d %s error=%lu\n", __LINE__, #c, GetLastError()); failures++; } } while (0)
void ubi_log(const char *format, ...)
{ (void)format; }
typedef struct received { unsigned count, bytes; uint16_t id; unsigned flags; } received;
static int on_frame(void *arg, uint16_t id, unsigned char flags, const unsigned char *body, size_t length)
{
    received *r=arg;
    r->count++;r->bytes+=(unsigned)length;r->id=id;r->flags=flags;
    if (length) CHECK(body[0]==0x12);
    return 1;
}
static int server_write(HANDLE game, const void *data, DWORD size)
{
    OVERLAPPED ov={0};DWORD wrote=0;
    ov.hEvent=CreateEventW(NULL,TRUE,FALSE,NULL);
    if (!ov.hEvent) return 0;
    BOOL ok=WriteFile(game,data,size,&wrote,&ov);
    if (!ok && GetLastError()==ERROR_IO_PENDING) {
        if (WaitForSingleObject(ov.hEvent,2000)!=WAIT_OBJECT_0) CancelIo(game);
        ok=GetOverlappedResult(game,&ov,&wrote,TRUE);
    }
    CloseHandle(ov.hEvent);
    return ok && wrote==size;
}
int main(void)
{
    osi_frames *frames=calloc(1,sizeof(*frames));CHECK(frames!=NULL);
    if (!frames) return 1;
    const unsigned char one[]={0,3,2,0x12,0x34,0x12,0x34,0x56};
    for (unsigned split=0;split<=sizeof(one);split++) {
        memset(frames,0,sizeof(*frames));received r={0};
        CHECK(osi_feed(frames,one,split,on_frame,&r));
        CHECK(osi_feed(frames,one+split,sizeof(one)-split,on_frame,&r));
        CHECK(r.count==1 && r.id==0x1234 && r.flags==2 && r.bytes==3 && frames->used==0);
    }
    memset(frames,0,sizeof(*frames));received r={0};
    for (unsigned i=0;i<sizeof(one);i++) CHECK(osi_feed(frames,one+i,1,on_frame,&r));
    CHECK(r.count==1);
    const unsigned char invalid[]={0xff,0xfe,0,0,1};
    CHECK(!osi_feed(frames,invalid,sizeof(invalid),on_frame,&r));CHECK(frames->failed);
    CHECK(!osi_feed(frames,one,sizeof(one),on_frame,&r));
    memset(frames,0,sizeof(*frames));r=(received){0};
    unsigned char *large=calloc(1,OSI_MAX_PAYLOAD+OSI_HEADER);CHECK(large!=NULL);
    if (!large) { free(frames);return 1; }
    large[0]=0xff;large[1]=0xfd;large[4]=9;large[5]=0x12;
    CHECK(osi_feed(frames,large,OSI_MAX_PAYLOAD+OSI_HEADER,on_frame,&r));
    CHECK(r.count==1 && r.bytes==OSI_MAX_PAYLOAD && r.id==9);
    free(large);free(frames);
    /* Every iteration creates a genuine connected server endpoint, consumes
     * fragmented/coalesced requests, then releases the peer after game close. */
    for (unsigned cycle=0;cycle<32;cycle++) {
        HANDLE game=osi_open();CHECK(game!=INVALID_HANDLE_VALUE);
        if (game==INVALID_HANDLE_VALUE) break;
        DWORD mode=0;CHECK(GetNamedPipeInfo(game,&mode,NULL,NULL,NULL));
        CHECK((mode&PIPE_SERVER_END)==PIPE_SERVER_END);
        HANDLE duplicate=osi_open();CHECK(duplicate==INVALID_HANDLE_VALUE);
        CHECK(server_write(game,one,2));osi_tick();CHECK(osi.decoder.count==0);
        CHECK(server_write(game,one+2,sizeof(one)-2));osi_tick();
        CHECK(osi.decoder.count==1);
        CHECK(server_write(game,one,sizeof(one)));CHECK(server_write(game,one,sizeof(one)));osi_tick();
        CHECK(osi.decoder.count==3);
        /* No unsupported operation produces a success message. */
        DWORD waiting=1;CHECK(PeekNamedPipe(game,NULL,0,NULL,&waiting,NULL));CHECK(waiting==0);
        if (!cycle) {
            CHECK(server_write(game,invalid,sizeof(invalid)));osi_tick();CHECK(osi.peer==INVALID_HANDLE_VALUE);
        }
        CloseHandle(game);osi_tick();CHECK(osi.peer==INVALID_HANDLE_VALUE);
    }
    /* DLL/module teardown closes only the peer it owns, leaving the game's
     * endpoint valid but disconnected, so the game can release it normally. */
    HANDLE game=osi_open();CHECK(game!=INVALID_HANDLE_VALUE);osi_stop();
    CHECK(osi.peer==INVALID_HANDLE_VALUE);
    if (game!=INVALID_HANDLE_VALUE) CHECK(CloseHandle(game));
    puts(failures?"FAILED":"OK");return failures!=0;
}
