/* SPDX-License-Identifier: LGPL-2.1-or-later */
#ifndef PW_VK_STAGE_H
#define PW_VK_STAGE_H
/* vk_batch_stage (tools/wine_vk_batch_stage.py): one buffer for the deferred Vulkan calls of every thread.
 * A call is encoded in place under a short lock, so the order of the buffer is the order of the calls, and the drain
 * hands that same buffer to the Unix side and leaves the other one to be filled: no ring, no merge, no copy.
 * The record framing is pw_vk_command_stream.h's. Drains are serialized by the caller, which must be done with the
 * batch it took before it takes the next one. */
#include <stdatomic.h>
#include <string.h>
#include "pw_vk_command_stream.h"
struct pw_vk_stage {
    _Atomic uint32_t owner; /* thread id, 0 free */
    _Atomic uint32_t used;  /* bytes of complete records; written last, so a thread that dies inside leaves none */
    unsigned char *fill, *spare;
    uint32_t capacity;
    uint64_t next;
};
static inline void pw_vk_stage_init(struct pw_vk_stage *s, void *a, void *b, uint32_t capacity)
{
    atomic_init(&s->owner, 0); atomic_init(&s->used, 0);
    s->fill = a; s->spare = b; s->capacity = capacity & ~7u; s->next = 1;
}
static inline int pw_vk_stage_try(struct pw_vk_stage *s, uint32_t tid)
{
    uint32_t free = 0;
    return atomic_compare_exchange_strong_explicit(&s->owner, &free, tid, memory_order_acquire, memory_order_relaxed);
}
/* Take the lock over from a holder known to be gone. */
static inline int pw_vk_stage_steal(struct pw_vk_stage *s, uint32_t holder, uint32_t tid)
{
    return atomic_compare_exchange_strong_explicit(&s->owner, &holder, tid, memory_order_acquire, memory_order_relaxed);
}
static inline void pw_vk_stage_release(struct pw_vk_stage *s)
{
    atomic_store_explicit(&s->owner, 0, memory_order_release);
}
/* Lock held. Where the next payload goes (8-aligned) and its room, or NULL when less than least is left. */
static inline unsigned char *pw_vk_stage_payload(struct pw_vk_stage *s, uint32_t least, uint32_t *room)
{
    uint32_t used = atomic_load_explicit(&s->used, memory_order_relaxed);
    if (s->capacity - used < PW_VK_STREAM_HEADER + least) return NULL;
    *room = s->capacity - used - PW_VK_STREAM_HEADER;
    return s->fill + used + PW_VK_STREAM_HEADER;
}
/* Lock held, bytes <= the room pw_vk_stage_payload gave. */
static inline void pw_vk_stage_commit(struct pw_vk_stage *s, uint32_t opcode, uint32_t bytes)
{
    uint32_t used = atomic_load_explicit(&s->used, memory_order_relaxed), padded = (bytes + 7) & ~7u, i;
    unsigned char *record = s->fill + used;
    uint32_t header[8] = {PW_VK_STREAM_MAGIC, PW_VK_STREAM_VERSION, PW_VK_STREAM_HEADER + padded, opcode, bytes, 0,
                          (uint32_t)s->next, (uint32_t)(s->next >> 32)};
    for (i = bytes; i < padded; i++) record[PW_VK_STREAM_HEADER + i] = 0;
    memcpy(record, header, sizeof(header));
    s->next++;
    atomic_store_explicit(&s->used, used + PW_VK_STREAM_HEADER + padded, memory_order_release);
}
static inline int pw_vk_stage_pending(struct pw_vk_stage *s)
{
    return atomic_load_explicit(&s->used, memory_order_acquire) != 0;
}
/* Lock held. The records so far, valid until the next take; *next is the ticket the following record will get. */
static inline void *pw_vk_stage_take(struct pw_vk_stage *s, size_t *bytes, uint64_t *next)
{
    unsigned char *batch = s->fill;
    *bytes = atomic_load_explicit(&s->used, memory_order_relaxed); *next = s->next;
    s->fill = s->spare; s->spare = batch;
    atomic_store_explicit(&s->used, 0, memory_order_release);
    return batch;
}
#endif
