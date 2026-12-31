/* SPDX-License-Identifier: LGPL-2.1-or-later */
/* FFmpeg H.264 decoder core of msmpeg2vdec.dll's Media Foundation transform (h264_decoder.c). It has no Windows
 * dependency, so tests/test_h264_decoder_host.py builds and checks it on the host. */
#ifndef PW_H264_H
#define PW_H264_H

#include <libavcodec/avcodec.h>

/* input samples kept until the caller reads the frames before them */
#define PW_H264_QUEUE_LENGTH 16

enum pw_h264_format
{
    PW_H264_NV12,
    PW_H264_YV12,
    PW_H264_I420, /* and IYUV */
    PW_H264_YUY2,
};

struct pw_h264;

/* extra is an Annex-B SPS/PPS (MF_MT_MPEG_SEQUENCE_HEADER) or NULL. low_latency: every sample ends an access unit,
 * and frames are given in FFmpeg's no-delay order. threads: the most decoding threads to use. */
int pw_h264_open(struct pw_h264 **out, const unsigned char *extra, unsigned int extra_size, int low_latency, int threads);
void pw_h264_close(struct pw_h264 *decoder);

/* Queue Annex-B data cut at any place, of pts AV_NOPTS_VALUE or 100 ns units. AVERROR(EAGAIN): the queue is full. */
int pw_h264_push(struct pw_h264 *decoder, const unsigned char *data, unsigned int size, long long pts, long long duration);
/* Queue a drain: every frame of the data before it is given, without waiting for more. */
void pw_h264_push_drain(struct pw_h264 *decoder);
/* The next frame in display order. AVERROR(EAGAIN): more input is needed. Its size is the coded one, with the
 * cropping in crop_*; duration is that of the sample with its pts, or 0. */
int pw_h264_receive(struct pw_h264 *decoder, AVFrame *frame);
/* Drop the queue and the frames not given yet. The parameter sets are kept. */
void pw_h264_flush(struct pw_h264 *decoder);
/* Packets FFmpeg refused since the decoder was opened. */
unsigned int pw_h264_errors(const struct pw_h264 *decoder);

/* 8-bit 4:2:0 or monochrome, what Windows' decoder accepts */
int pw_h264_format_supported(const AVFrame *frame);
/* Bytes of an image of height rows, pitch being the luma's (YUY2: the packed row's). 0 if it does not fit. */
unsigned int pw_h264_image_size(enum pw_h264_format format, unsigned int pitch, unsigned int height);
void pw_h264_copy(const AVFrame *frame, enum pw_h264_format format, unsigned char *dst, unsigned int pitch);

#endif
