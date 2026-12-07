/* SPDX-License-Identifier: GPL-3.0-or-later */
/* AC2 OSI byte-stream framing, independently described from the user's capture:
 * big-endian payload length, flags byte, big-endian message id, payload.
 * The Windows consumer adds 2 in a uint16_t, so lengths above 65533 are invalid.
 * Framing does not imply support for any application request or entitlement. */
#ifndef ORBIT_OSI_FRAME_H
#define ORBIT_OSI_FRAME_H
#include <stddef.h>
#include <stdint.h>
#include <string.h>
#define OSI_MAX_PAYLOAD 65533u
#define OSI_HEADER 5u
typedef struct osi_frames {
    unsigned char bytes[OSI_HEADER + OSI_MAX_PAYLOAD];
    size_t used, needed;
    uint32_t count;
    int failed;
} osi_frames;
typedef int (*osi_frame_fn)(void *, uint16_t, unsigned char, const unsigned char *, size_t);
static int osi_feed(osi_frames *s, const void *input, size_t size, osi_frame_fn consume, void *user)
{
    const unsigned char *p = input;
    if (s->failed || (!p && size)) return 0;
    while (size) {
        const size_t target = s->needed ? s->needed : OSI_HEADER;
        size_t take = target - s->used;
        if (take > size) take = size;
        memcpy(s->bytes + s->used, p, take);
        s->used += take; p += take; size -= take;
        if (!s->needed && s->used == OSI_HEADER) {
            const size_t length = ((size_t)s->bytes[0] << 8) | s->bytes[1];
            if (length > OSI_MAX_PAYLOAD) { s->failed = 1; return 0; }
            s->needed = OSI_HEADER + length;
        }
        if (s->needed && s->used == s->needed) {
            const uint16_t id = ((uint16_t)s->bytes[3] << 8) | s->bytes[4];
            s->count++;
            if (!consume(user, id, s->bytes[2], s->bytes + OSI_HEADER, s->needed - OSI_HEADER)) {
                s->failed = 1; return 0;
            }
            s->used = s->needed = 0;
        }
    }
    return 1;
}
#endif
