/* SPDX-License-Identifier: LGPL-2.1-or-later */
/* FFmpeg H.264 decoder core of msmpeg2vdec.dll. See pw_h264.h. */
#include <errno.h>
#include <limits.h>
#include <string.h>

#include <libavcodec/avcodec.h>
#include <libavutil/error.h>
#include <libavutil/mem.h>
#include <libavutil/pixdesc.h>

#include "pw_h264.h"

#define DURATIONS 64
#define MAX_HEADERS 65536
/* there is never a drain next to another one, so a drain always has a slot */
#define SLOTS (2 * PW_H264_QUEUE_LENGTH + 1)

struct item
{
    unsigned char *data; /* NULL: a drain */
    unsigned int size, offset;
    long long pts;
    int has_picture;
};

struct pw_h264
{
    AVCodecContext *context;
    AVCodecParserContext *parser;
    AVPacket *packet;
    int packet_ready;
    unsigned char *headers;       /* parameter sets and SEI that came without a picture: they go with the next one */
    unsigned int headers_size;
    int low_latency;
    int parser_flushed;           /* the parser's rest was taken for the drain at the head of the queue */
    unsigned int in_decoder;      /* packets a drain could bring frames out of */
    unsigned int errors;

    struct item queue[SLOTS];
    unsigned int queue_first, queue_count, samples;

    struct {long long pts, duration;} durations[DURATIONS];
    unsigned int duration_next;
};

static int open_parser(struct pw_h264 *decoder)
{
    if (decoder->parser) av_parser_close(decoder->parser);
    decoder->parser = av_parser_init(AV_CODEC_ID_H264);
    return decoder->parser ? 0 : AVERROR(ENOMEM);
}

int pw_h264_open(struct pw_h264 **out, const unsigned char *extra, unsigned int extra_size, int low_latency, int threads)
{
    const AVCodec *codec;
    struct pw_h264 *decoder;
    AVCodecContext *context;
    int ret = AVERROR(ENOMEM);

    *out = NULL;
    if (extra_size > INT_MAX - AV_INPUT_BUFFER_PADDING_SIZE) return AVERROR(EINVAL);
    if (!(codec = avcodec_find_decoder(AV_CODEC_ID_H264))) return AVERROR_DECODER_NOT_FOUND;
    if (!(decoder = av_mallocz(sizeof(*decoder)))) return AVERROR(ENOMEM);
    decoder->low_latency = low_latency;
    if (!(context = decoder->context = avcodec_alloc_context3(codec)) || !(decoder->packet = av_packet_alloc()) ||
            open_parser(decoder) < 0)
        goto failed;
    context->pkt_timebase = (AVRational){1, 10000000};
    context->apply_cropping = 0;
    /* A broken stream is reported by the transform, not once per macroblock on stderr. */
    context->log_level_offset = AV_LOG_DEBUG - AV_LOG_ERROR;
    /* Without the VUI's reorder depth FFmpeg starts with no delay and drops the frames it finds late. Strict
     * compliance derives the depth from the level instead, as the standard (and Windows' decoder) does. */
    if (!low_latency) context->strict_std_compliance = FF_COMPLIANCE_STRICT;
    context->thread_count = threads > 1 ? threads : 1;
    context->thread_type = low_latency ? FF_THREAD_SLICE : FF_THREAD_FRAME | FF_THREAD_SLICE;
    if (extra_size)
    {
        if (!(context->extradata = av_mallocz(extra_size + AV_INPUT_BUFFER_PADDING_SIZE))) goto failed;
        memcpy(context->extradata, extra, extra_size);
        context->extradata_size = extra_size;
    }
    if ((ret = avcodec_open2(context, codec, NULL)) < 0) goto failed;
    pw_h264_flush(decoder);
    *out = decoder;
    return 0;

failed:
    pw_h264_close(decoder);
    return ret;
}

static void pop_item(struct pw_h264 *decoder)
{
    if (decoder->queue[decoder->queue_first].data) decoder->samples--;
    av_freep(&decoder->queue[decoder->queue_first].data);
    decoder->queue_first = (decoder->queue_first + 1) % SLOTS;
    decoder->queue_count--;
}

void pw_h264_flush(struct pw_h264 *decoder)
{
    unsigned int i;

    while (decoder->queue_count) pop_item(decoder);
    av_packet_unref(decoder->packet);
    decoder->packet_ready = 0;
    decoder->parser_flushed = 0;
    decoder->in_decoder = 0;
    for (i = 0; i < DURATIONS; i++) decoder->durations[i].pts = AV_NOPTS_VALUE;
    open_parser(decoder);
    avcodec_flush_buffers(decoder->context);
}

void pw_h264_close(struct pw_h264 *decoder)
{
    if (!decoder) return;
    while (decoder->queue_count) pop_item(decoder);
    if (decoder->parser) av_parser_close(decoder->parser);
    avcodec_free_context(&decoder->context);
    av_packet_free(&decoder->packet);
    av_free(decoder->headers);
    av_free(decoder);
}

unsigned int pw_h264_errors(const struct pw_h264 *decoder)
{
    return decoder->errors;
}

/* Does the data hold a coded slice (NAL types 1 to 5)? */
static int has_picture(const unsigned char *data, unsigned int size)
{
    unsigned int i;

    for (i = 0; i + 3 < size; i++)
        if (!data[i] && !data[i + 1] && data[i + 2] == 1 && (data[i + 3] & 0x1f) >= 1 && (data[i + 3] & 0x1f) <= 5)
            return 1;
    return 0;
}

static struct item *new_item(struct pw_h264 *decoder)
{
    struct item *item = &decoder->queue[(decoder->queue_first + decoder->queue_count) % SLOTS];

    memset(item, 0, sizeof(*item));
    return item;
}

int pw_h264_push(struct pw_h264 *decoder, const unsigned char *data, unsigned int size, long long pts, long long duration)
{
    struct item *item;

    if (size > INT_MAX - AV_INPUT_BUFFER_PADDING_SIZE) return AVERROR(EINVAL);
    if (decoder->samples == PW_H264_QUEUE_LENGTH) return AVERROR(EAGAIN);
    if (!size) return 0;
    item = new_item(decoder);
    if (!(item->data = av_malloc(size + AV_INPUT_BUFFER_PADDING_SIZE))) return AVERROR(ENOMEM);
    memcpy(item->data, data, size);
    memset(item->data + size, 0, AV_INPUT_BUFFER_PADDING_SIZE);
    item->size = size;
    item->pts = pts;
    item->has_picture = has_picture(data, size);
    decoder->queue_count++;
    decoder->samples++;
    if (pts != AV_NOPTS_VALUE)
    {
        decoder->durations[decoder->duration_next].pts = pts;
        decoder->durations[decoder->duration_next].duration = duration;
        decoder->duration_next = (decoder->duration_next + 1) % DURATIONS;
    }
    return 0;
}

void pw_h264_push_drain(struct pw_h264 *decoder)
{
    unsigned int last = (decoder->queue_first + decoder->queue_count + SLOTS - 1) % SLOTS;

    /* a second drain in a row asks for nothing more */
    if (decoder->queue_count && !decoder->queue[last].data) return;
    new_item(decoder);
    decoder->queue_count++;
}

/* Give the parser data (or, with size 0, take what it holds). Sets packet_ready for a whole access unit. */
static int parse(struct pw_h264 *decoder, const unsigned char *data, int size, long long pts, int *used)
{
    unsigned char *unit = NULL;
    int unit_size = 0, ret;

    *used = av_parser_parse2(decoder->parser, decoder->context, &unit, &unit_size, data, size, pts, AV_NOPTS_VALUE, 0);
    if (*used < 0) return *used;
    if (!unit_size) return 0;
    if (!has_picture(unit, unit_size))
    {
        unsigned char *headers;

        if (unit_size > MAX_HEADERS) return 0;
        if (decoder->headers_size + unit_size > MAX_HEADERS) decoder->headers_size = 0;
        if (!(headers = av_realloc(decoder->headers, decoder->headers_size + unit_size))) return AVERROR(ENOMEM);
        memcpy(headers + decoder->headers_size, unit, unit_size);
        decoder->headers = headers;
        decoder->headers_size += unit_size;
        return 0;
    }
    if (unit_size > INT_MAX - AV_INPUT_BUFFER_PADDING_SIZE - MAX_HEADERS) return AVERROR(EINVAL);
    if ((ret = av_new_packet(decoder->packet, decoder->headers_size + unit_size)) < 0) return ret;
    if (decoder->headers_size) memcpy(decoder->packet->data, decoder->headers, decoder->headers_size);
    memcpy(decoder->packet->data + decoder->headers_size, unit, unit_size);
    decoder->headers_size = 0;
    decoder->packet->pts = decoder->parser->pts;
    decoder->packet_ready = 1;
    return 0;
}

/* Work on the head of the queue until there is a packet, a drain reaches FFmpeg or the queue is empty (EAGAIN). */
static int next_packet(struct pw_h264 *decoder)
{
    int used, ret, stalled = 0;

    while (decoder->queue_count)
    {
        struct item *item = &decoder->queue[decoder->queue_first];

        if (!item->data)
        {
            if (!decoder->parser_flushed)
            {
                decoder->parser_flushed = 1;
                if ((ret = parse(decoder, NULL, 0, AV_NOPTS_VALUE, &used)) < 0) return ret;
                if (decoder->packet_ready) return 0;
            }
            decoder->parser_flushed = 0;
            pop_item(decoder);
            if ((ret = open_parser(decoder)) < 0) return ret;
            /* FFmpeg forgets its reference frames after a drain, so do not ask for one with nothing to bring out. */
            if (!decoder->in_decoder) continue;
            return avcodec_send_packet(decoder->context, NULL);
        }
        if (item->offset < item->size)
        {
            if ((ret = parse(decoder, item->data + item->offset, item->size - item->offset, item->pts, &used)) < 0)
                return ret;
            item->offset += used;
            /* The parser may stop once at the place it was in; never let it stop there forever. */
            if (used || decoder->packet_ready) stalled = 0;
            else if (stalled++) item->offset = item->size;
        }
        else
        {
            int complete = decoder->low_latency && item->has_picture;

            pop_item(decoder);
            if (complete)
            {
                if ((ret = parse(decoder, NULL, 0, AV_NOPTS_VALUE, &used)) < 0) return ret;
                /* A parser is not made to go on after its end: with a start code cut in two there, FFmpeg's reads
                 * before its buffer. */
                if ((ret = open_parser(decoder)) < 0) return ret;
            }
        }
        if (decoder->packet_ready) return 0;
    }
    return AVERROR(EAGAIN);
}

int pw_h264_receive(struct pw_h264 *decoder, AVFrame *frame)
{
    unsigned int i;
    int ret;

    for (;;)
    {
        if (!(ret = avcodec_receive_frame(decoder->context, frame)))
        {
            /* Without low latency the frame threads hold packets too, so only a drain empties the decoder. */
            if (decoder->low_latency && decoder->in_decoder) decoder->in_decoder--;
            frame->duration = 0;
            for (i = 0; frame->pts != AV_NOPTS_VALUE && i < DURATIONS; i++)
                if (decoder->durations[i].pts == frame->pts) frame->duration = decoder->durations[i].duration;
            return 0;
        }
        if (ret == AVERROR_EOF)
        {
            /* drained: ready for the next packets */
            avcodec_flush_buffers(decoder->context);
            decoder->in_decoder = 0;
        }
        else if (ret != AVERROR(EAGAIN))
        {
            if (ret == AVERROR(ENOMEM)) return ret;
            /* a damaged picture; the ones after it may be good */
            decoder->errors++;
            if (decoder->low_latency && decoder->in_decoder) decoder->in_decoder--;
            continue;
        }

        if (!decoder->packet_ready)
        {
            if ((ret = next_packet(decoder)) < 0) return ret;
            if (!decoder->packet_ready) continue;
        }
        ret = avcodec_send_packet(decoder->context, decoder->packet);
        if (ret == AVERROR(EAGAIN)) continue;
        av_packet_unref(decoder->packet);
        decoder->packet_ready = 0;
        if (ret == AVERROR(ENOMEM)) return ret;
        if (ret < 0) decoder->errors++;
        else decoder->in_decoder++;
    }
}

int pw_h264_format_supported(const AVFrame *frame)
{
    return frame->format == AV_PIX_FMT_YUV420P || frame->format == AV_PIX_FMT_YUVJ420P || frame->format == AV_PIX_FMT_GRAY8;
}

unsigned int pw_h264_image_size(enum pw_h264_format format, unsigned int pitch, unsigned int height)
{
    unsigned long long size = (unsigned long long)pitch * height;

    if (format == PW_H264_NV12) size += (unsigned long long)pitch * ((height + 1) / 2);
    else if (format != PW_H264_YUY2) size += 2ull * (pitch / 2) * ((height + 1) / 2);
    return size > UINT_MAX ? 0 : size;
}

static void copy_plane(unsigned char *dst, unsigned int dst_pitch, const unsigned char *src, int src_pitch,
        unsigned int width, unsigned int height)
{
    for (; height--; dst += dst_pitch, src += src_pitch) memcpy(dst, src, width);
}

void pw_h264_copy(const AVFrame *frame, enum pw_h264_format format, unsigned char *dst, unsigned int pitch)
{
    unsigned int width = frame->width, height = frame->height, chroma_width = (width + 1) / 2, x, y;
    unsigned int chroma_height = (height + 1) / 2, chroma_pitch = pitch / 2;
    unsigned char *chroma = dst + (size_t)pitch * height;
    int gray = frame->format == AV_PIX_FMT_GRAY8, v_first = format == PW_H264_YV12;

    if (format == PW_H264_YUY2)
    {
        for (y = 0; y < height; y++, dst += pitch)
        {
            const unsigned char *luma = frame->data[0] + (ptrdiff_t)y * frame->linesize[0];
            const unsigned char *u = gray ? NULL : frame->data[1] + (ptrdiff_t)(y / 2) * frame->linesize[1];
            const unsigned char *v = gray ? NULL : frame->data[2] + (ptrdiff_t)(y / 2) * frame->linesize[2];

            for (x = 0; x < width / 2; x++)
            {
                dst[4 * x] = luma[2 * x];
                dst[4 * x + 1] = gray ? 128 : u[x];
                dst[4 * x + 2] = luma[2 * x + 1];
                dst[4 * x + 3] = gray ? 128 : v[x];
            }
        }
        return;
    }

    copy_plane(dst, pitch, frame->data[0], frame->linesize[0], width, height);
    if (gray)
        memset(chroma, 128, pw_h264_image_size(format, pitch, height) - (size_t)pitch * height);
    else if (format == PW_H264_NV12)
    {
        for (y = 0; y < chroma_height; y++, chroma += pitch)
        {
            const unsigned char *u = frame->data[1] + (ptrdiff_t)y * frame->linesize[1];
            const unsigned char *v = frame->data[2] + (ptrdiff_t)y * frame->linesize[2];

            for (x = 0; x < chroma_width; x++)
            {
                chroma[2 * x] = u[x];
                chroma[2 * x + 1] = v[x];
            }
        }
    }
    else
    {
        copy_plane(chroma, chroma_pitch, frame->data[1 + v_first], frame->linesize[1 + v_first], chroma_width, chroma_height);
        copy_plane(chroma + (size_t)chroma_pitch * chroma_height, chroma_pitch, frame->data[2 - v_first],
                frame->linesize[2 - v_first], chroma_width, chroma_height);
    }
}
