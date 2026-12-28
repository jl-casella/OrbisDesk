#!/usr/bin/env python3
# SPDX-License-Identifier: LGPL-2.1-or-later
"""vk_batch_run (on by default): a thread's consecutive 32-bit Vulkan records move through the batch together.

GTA IV on 07.90 (run-0016, 3,300 samples of the thread that limits its frame rate): 41% in the 32-bit winevulkan.dll,
~20,000 records a frame. For every record, collect() looked through every producer's ring from the first one again,
copied that record out alone and validated it, and the Unix side validated the whole batch before each of its two
passes. With PW_VK_BATCH_RUN=1:
- collect() starts at the ring that had the last record and takes every consecutive ticket it holds in one copy,
  validated once with the same framing check, never past the drain's marker;
- append writes a record that does not wrap straight into the ring instead of through three memcpy calls;
- the Unix side's second pass does not repeat the framing validation the first pass just did (each record is still
  decoded with its bounds, and the semantic preflight still covers the whole batch before anything runs).
Ticket order, the wire format, FULL/PENDING, the publishing/quiesce handshake and the original paths (0)
do not change. Applied after every other patch of these files (tools/build-winevulkan-batch.py)."""


def replace(text, old, new):
    if text.count(old) != 1 or new in text:
        raise ValueError('Vulkan batch run context mismatch: ' + old[:90])
    return text.replace(old, new)


def patch_spsc_header(text):
    return replace(text, 'int pw_vk_spsc_take(struct pw_vk_spsc *,', '''/* OrbisDesk (tools/wine_vk_batch_run.py). Set before the first append; 0 keeps the original append. */
void pw_vk_spsc_run_set(int enabled);
/* As pw_vk_spsc_take for expected and every consecutive sequence after it in this ring, up to last and to what fits:
 * one copy, one release. *records is how many. Errors leave the ring untouched. */
int pw_vk_spsc_take_run(struct pw_vk_spsc *, uint64_t expected, uint64_t last, void *scratch,
                        size_t capacity, size_t *bytes, size_t *records);
int pw_vk_spsc_take(struct pw_vk_spsc *,''')


def patch_spsc(text):
    text = replace(text, 'void pw_vk_spsc_sequence_init(', '''/* OrbisDesk (tools/wine_vk_batch_run.py) */
static int run_enabled;
void pw_vk_spsc_run_set(int enabled){run_enabled=!!enabled;}
/* total is 8-aligned and at most 7 bytes longer than the record: the last word carries the zero padding */
static void write_record(unsigned char *dst, const unsigned char *header, const unsigned char *payload, size_t bytes)
{
    size_t i, words = bytes & ~(size_t)7;
    memcpy(dst, header, PW_VK_STREAM_HEADER); dst += PW_VK_STREAM_HEADER;
    if (words > 256) memcpy(dst, payload, words);
    else for (i = 0; i < words; i += 8) memcpy(dst + i, payload + i, 8);
    if (bytes != words) {
        unsigned char tail[8] = {0};
        for (i = words; i < bytes; ++i) tail[i - words] = payload[i];
        memcpy(dst + words, tail, 8);
    }
}
void pw_vk_spsc_sequence_init(''')
    text = replace(text, '''    copy_in(s, write, header, sizeof(header));
''', '''    if (run_enabled && s->capacity - ((size_t)write & (s->capacity - 1)) >= total)
        write_record(s->arena + ((size_t)write & (s->capacity - 1)), header, payload, bytes);
    else {
    copy_in(s, write, header, sizeof(header));
''')
    text = replace(text, '''padding, total - sizeof(header) - bytes);
''', '''padding, total - sizeof(header) - bytes);
    }
''')
    return text + '''int pw_vk_spsc_take_run(struct pw_vk_spsc *s, uint64_t expected, uint64_t last, void *scratch,
                        size_t capacity, size_t *bytes, size_t *records)
{
    unsigned char wrapped[PW_VK_STREAM_HEADER];
    uint64_t read, write, at, ticket;
    size_t used = 0, count = 0, total, payload, pos, checked;
    if (!s || !s->arena || !expected || !bytes || !records || !range(scratch, capacity) ||
        overlaps(s->arena, s->capacity, scratch, capacity)) return PW_VK_STREAM_INVALID;
    *bytes = *records = 0;
    read = atomic_load_explicit(&s->read, memory_order_relaxed);
    write = atomic_load_explicit(&s->write, memory_order_acquire);
    if (write < read || write - read > s->capacity) return PW_VK_STREAM_INVALID;
    for (at = read; at != write && expected + count <= last; at += total) {
        const unsigned char *header;
        if (write - at < PW_VK_STREAM_HEADER) return PW_VK_STREAM_INVALID;
        pos = (size_t)at & (s->capacity - 1); header = s->arena + pos;
        if (s->capacity - pos < PW_VK_STREAM_HEADER) {copy_out(s, at, wrapped, sizeof(wrapped)); header = wrapped;}
        ticket = get32(header + 24) | (uint64_t)get32(header + 28) << 32;
        total = get32(header + 8); payload = get32(header + 16);
        if (get32(header) != PW_VK_STREAM_MAGIC || get32(header + 4) != PW_VK_STREAM_VERSION ||
            !get32(header + 12) || get32(header + 20) || !ticket ||
            total < PW_VK_STREAM_HEADER || total > write - at || (total & 7) ||
            payload > total - PW_VK_STREAM_HEADER || total - PW_VK_STREAM_HEADER - payload >= 8 ||
            ticket < expected + count) return PW_VK_STREAM_INVALID;
        if (ticket > expected + count) break;
        if (total > capacity - used) {if (!count) return PW_VK_STREAM_FULL; break;}
        used += total; ++count;
    }
    if (!count) return PW_VK_STREAM_PENDING;
    copy_out(s, read, scratch, used);
    /* the framing check of pw_vk_spsc_take, padding included, before the bytes are released */
    if (pw_vk_stream_validate(scratch, used, &checked) || checked != count) return PW_VK_STREAM_INVALID;
    atomic_store_explicit(&s->read, read + used, memory_order_release);
    *bytes = used; *records = count;
    return PW_VK_STREAM_OK;
}
'''


def patch_stream_header(text):
    return replace(text, 'int pw_vk_stream_replay(const void *batch,', '''/* OrbisDesk (tools/wine_vk_batch_run.py): pw_vk_stream_replay without its whole-batch validation, only for a batch
 * that just passed it. Every record is still decoded with its bounds. */
int pw_vk_stream_replay_validated(const void *batch, size_t bytes, pw_vk_stream_replay_fn,
                                  void *context, size_t *completed);
int pw_vk_stream_replay(const void *batch,''')


def patch_stream(text):
    return text + '''int pw_vk_stream_replay_validated(const void *batch, size_t bytes, pw_vk_stream_replay_fn callback,
                                  void *context, size_t *completed)
{
    const unsigned char *data = batch;
    struct pw_vk_stream_record record;
    size_t cursor = 0, size;
    if (!callback || !completed || !valid_range(batch, bytes)) return PW_VK_STREAM_INVALID;
    *completed = 0;
    while (cursor < bytes) {
        if (decode(data + cursor, bytes - cursor, &record, &size)) return PW_VK_STREAM_INVALID;
        if (callback(context, &record)) return PW_VK_STREAM_REPLAY_FAILED;
        ++*completed; cursor += size;
    }
    return PW_VK_STREAM_OK;
}
'''


def patch_batch_pe(text):
    text = replace(text, 'static LONG sticky_disabled;', 'static LONG sticky_disabled;\nstatic BOOL batch_run; /* vk_batch_run, tools/wine_vk_batch_run.py */')
    text = replace(text, ' uint64_t marker=pw_vk_spsc_marker(&stream_sequence);size_t n,i;\n',
                   ' uint64_t marker=pw_vk_spsc_marker(&stream_sequence);size_t n,i,recent=0;\n')
    text = replace(text, '   size_t used;int status=pw_vk_spsc_take(&list[i]->stream,next_replay,scratch+*bytes,PW_VK_BATCH_SCRATCH-*bytes,&used);',
                   '''   size_t used,taken=1,at=batch_run?(recent+i<n?recent+i:recent+i-n):i;
   int status=batch_run?pw_vk_spsc_take_run(&list[at]->stream,next_replay,marker,scratch+*bytes,PW_VK_BATCH_SCRATCH-*bytes,&used,&taken)
                       :pw_vk_spsc_take(&list[at]->stream,next_replay,scratch+*bytes,PW_VK_BATCH_SCRATCH-*bytes,&used);''')
    text = replace(text, '*bytes+=used;(*records)++;next_replay++;found=TRUE;break;',
                   '*bytes+=used;*records+=taken;next_replay+=taken;recent=at;found=TRUE;break;')
    return text


def patch_batch_env(text):
    text = replace(text, ' pw_vk_spsc_sequence_init(&stream_sequence);\n',
                   ' batch_run=GetEnvironmentVariableA("PW_VK_BATCH_RUN",env,sizeof(env))==1&&env[0]==\'1\';pw_vk_spsc_run_set(batch_run);\n'
                   ' pw_vk_spsc_sequence_init(&stream_sequence);\n')
    return replace(text, 'ERR("PW_VK_BATCH on=%u stats=%u (OrbisDesk 04.34)\\n",enabled,stats_enabled);',
                   'ERR("PW_VK_BATCH on=%u stats=%u run=%u (OrbisDesk 04.34)\\n",enabled,stats_enabled,batch_run);')


def patch_batch_unix(text):
    text = replace(text, 'NTSTATUS pw_vk_batch_unix(void *args)\n{\n', '''/* vk_batch_run (tools/wine_vk_batch_run.py): the launcher's environment, the same value the PE side reads */
static int batch_run(void)
{
 static int state; /* 0 not read, 1 off, 2 on; every reader stores the same value */
 int now=__atomic_load_n(&state,__ATOMIC_RELAXED);
 if(!now){const char *env=getenv("PW_VK_BATCH_RUN");now=env&&!strcmp(env,"1")?2:1;__atomic_store_n(&state,now,__ATOMIC_RELAXED);}
 return now==2;
}
NTSTATUS pw_vk_batch_unix(void *args)
{
''')
    return replace(text, 'else if(pw_vk_stream_replay(UlongToPtr(p->batch),p->bytes,replay,&ctx,&completed)!=PW_VK_STREAM_OK)',
                   'else if((batch_run()?pw_vk_stream_replay_validated:pw_vk_stream_replay)(UlongToPtr(p->batch),p->bytes,replay,&ctx,&completed)!=PW_VK_STREAM_OK)')


def patch_tree(src):
    """Every file above, in a staged dlls/winevulkan."""
    for name, steps in (('pw_vk_spsc.h', (patch_spsc_header,)), ('pw_vk_spsc.c', (patch_spsc,)),
                        ('pw_vk_command_stream.h', (patch_stream_header,)), ('pw_vk_command_stream.c', (patch_stream,)),
                        ('pw_vk_batch_pe.c', (patch_batch_pe, patch_batch_env)), ('pw_vk_batch_unix.c', (patch_batch_unix,))):
        path = src / name
        text = path.read_text()
        for step in steps:
            text = step(text)
        path.write_text(text)
