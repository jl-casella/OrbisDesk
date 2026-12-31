/* SPDX-License-Identifier: LGPL-2.1-or-later */
/* Host checks of native/msmpeg2vdec/pw_h264_ffmpeg.c, built and run by tests/test_h264_decoder_host.py.
 * h264_decoder_host CLIP frames FORMAT THREADS LOWLAT NAL PADDING   prints each frame's time, duration and picture hash
 * h264_decoder_host CLIP damage SEED ROUNDS                         truncated, damaged and shuffled calls */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <libavutil/error.h>
#include <libavutil/log.h>
#include "pw_h264.h"

#define CHECK(x) do {if (!(x)) {printf("FAILED line %d: %s\n", __LINE__, #x); exit(1);}} while (0)

static unsigned char *clip;
static size_t clip_size;
static struct {unsigned int offset, size; long long pts;} samples[1000];
static unsigned int sample_count;

static unsigned int hash(unsigned int value, const unsigned char *data, size_t size)
{
    while (size--) value = (value ^ *data++) * 16777619u;
    return value;
}

static void show(const AVFrame *frame, enum pw_h264_format format, unsigned int padding)
{
    unsigned int width = frame->width - frame->crop_left - frame->crop_right, y, value = 2166136261u;
    unsigned int height = frame->height - frame->crop_top - frame->crop_bottom;
    unsigned int pitch = (format == PW_H264_YUY2 ? 2 : 1) * frame->width + padding;
    unsigned int size = pw_h264_image_size(format, pitch, frame->height);
    /* exactly the size said, so that the address sanitizer sees any byte beyond it */
    unsigned char *image = malloc(size), *chroma = image + pitch * frame->height;

    CHECK(image);
    CHECK(!frame->crop_left && !frame->crop_top);
    pw_h264_copy(frame, format, image, pitch);
    for (y = 0; y < height; y++) value = hash(value, image + y * pitch, format == PW_H264_YUY2 ? 2 * width : width);
    if (format == PW_H264_NV12) for (y = 0; y < height / 2; y++) value = hash(value, chroma + y * pitch, width);
    else if (format != PW_H264_YUY2)
        for (y = 0; y < (unsigned int)frame->height; y++)
            if (y % (frame->height / 2) < height / 2) value = hash(value, chroma + y * (pitch / 2), width / 2);
    printf("time %lld duration %lld hash %08x coded %dx%d shown %ux%u\n", (long long)frame->pts,
            (long long)frame->duration, value, frame->width, frame->height, width, height);
    free(image);
}

static unsigned int next_nal(const unsigned char *data, unsigned int size)
{
    unsigned int i;

    for (i = 3; i + 4 <= size; i++)
        if (!data[i] && !data[i + 1] && (data[i + 2] == 1 || (!data[i + 2] && data[i + 3] == 1))) return i;
    return size;
}

static void frames(enum pw_h264_format format, int threads, int low_latency, int nal, int padding)
{
    AVFrame *frame = av_frame_alloc();
    struct pw_h264 *decoder;
    unsigned int i, offset, size;
    int ret;

    CHECK(!pw_h264_open(&decoder, NULL, 0, low_latency, threads));
    CHECK(pw_h264_receive(decoder, frame) == AVERROR(EAGAIN));
    for (i = 0; i <= sample_count; i++)
    {
        if (i == sample_count) pw_h264_push_drain(decoder);
        else for (offset = 0; offset < samples[i].size; offset += size)
        {
            const unsigned char *data = clip + samples[i].offset + offset;

            size = nal ? next_nal(data, samples[i].size - offset) : samples[i].size;
            while ((ret = pw_h264_push(decoder, data, size, samples[i].pts, 400000)) == AVERROR(EAGAIN))
                if (!(ret = pw_h264_receive(decoder, frame))) {show(frame, format, padding); av_frame_unref(frame);}
            CHECK(!ret);
        }
        while (!(ret = pw_h264_receive(decoder, frame))) {show(frame, format, padding); av_frame_unref(frame);}
        CHECK(ret == AVERROR(EAGAIN));
    }
    printf("errors %u\n", pw_h264_errors(decoder));
    pw_h264_close(decoder);
    av_frame_free(&frame);
}

static void damage(unsigned int seed, int rounds)
{
    AVFrame *frame = av_frame_alloc();
    unsigned char *copy = malloc(clip_size);
    unsigned int i, total = 0, errors = 0;
    struct pw_h264 *decoder;
    int ret, round, tries;

    srand(seed);
    for (round = 0; round < rounds; round++)
    {
        size_t length = clip_size, offset = 0;

        memcpy(copy, clip, clip_size);
        if (round % 3 == 0) length = 1 + rand() % clip_size;
        if (round % 3 == 1) for (i = 1 + rand() % 400; i; i--) copy[rand() % clip_size] = rand();
        /* the parameter sets and the first slice's header */
        if (round % 3 == 2) for (i = 1 + rand() % 4; i; i--) copy[rand() % 100] ^= 1 << rand() % 8;

        CHECK(!pw_h264_open(&decoder, round % 5 ? NULL : copy, round % 5 ? 0 : 64, round & 1, 1 + round % 4));
        while (offset < length)
        {
            /* at any place, not only between samples */
            size_t size = 1 + rand() % 8000;

            if (size > length - offset) size = length - offset;
            ret = pw_h264_push(decoder, copy + offset, size, rand() % 8 ? (long long)offset : AV_NOPTS_VALUE, 1);
            CHECK(!ret || ret == AVERROR(EAGAIN));
            if (!ret) offset += size;
            if (rand() % 40 == 0) pw_h264_push_drain(decoder);
            if (rand() % 60 == 0) pw_h264_flush(decoder);
            if (ret || rand() % 3)
                for (tries = 0; !(ret = pw_h264_receive(decoder, frame)); tries++)
                {
                    enum pw_h264_format format = rand() % 4;
                    unsigned int pitch = (format == PW_H264_YUY2 ? 2 : 1) * frame->width + 2 * (rand() % 9);

                    CHECK(tries < 100);
                    if (pw_h264_format_supported(frame))
                    {
                        unsigned char *image = malloc(pw_h264_image_size(format, pitch, frame->height));
                        CHECK(image);
                        pw_h264_copy(frame, format, image, pitch);
                        free(image);
                    }
                    av_frame_unref(frame);
                    total++;
                }
        }
        pw_h264_push_drain(decoder);
        while (!(ret = pw_h264_receive(decoder, frame))) {av_frame_unref(frame); total++;}
        CHECK(ret == AVERROR(EAGAIN));
        errors += pw_h264_errors(decoder);
        pw_h264_close(decoder);
    }
    printf("rounds %d frames %u errors %u\n", rounds, total, errors);
    free(copy);
    av_frame_free(&frame);
}

int main(int argc, char **argv)
{
    unsigned int size, offset = 0;
    char name[1000];
    long long pts;
    FILE *file;

    CHECK(argc >= 5 && (file = fopen(argv[1], "rb")));
    av_log_set_level(AV_LOG_QUIET);
    fseek(file, 0, SEEK_END);
    clip_size = ftell(file);
    rewind(file);
    CHECK((clip = malloc(clip_size)) && fread(clip, 1, clip_size, file) == clip_size);
    fclose(file);
    snprintf(name, sizeof(name), "%s.txt", argv[1]);
    CHECK((file = fopen(name, "r")));
    while (sample_count < 1000 && fscanf(file, "%u %lld %*d", &size, &pts) == 2)
    {
        samples[sample_count].offset = offset;
        samples[sample_count].size = size;
        samples[sample_count++].pts = pts;
        offset += size;
    }
    fclose(file);
    CHECK(offset == clip_size);
    if (!strcmp(argv[2], "damage")) damage(atoi(argv[3]), atoi(argv[4]));
    else
    {
        CHECK(argc == 8);
        frames(!strcmp(argv[3], "NV12") ? PW_H264_NV12 : !strcmp(argv[3], "YV12") ? PW_H264_YV12
                : !strcmp(argv[3], "YUY2") ? PW_H264_YUY2 : PW_H264_I420,
                atoi(argv[4]), atoi(argv[5]), atoi(argv[6]), atoi(argv[7]));
    }
    free(clip);
    return 0;
}
