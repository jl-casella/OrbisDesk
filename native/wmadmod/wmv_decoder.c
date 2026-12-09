/* SPDX-License-Identifier: LGPL-2.1-or-later */
/* WMV1/2/3 and VC-1 Media Foundation decoder MFT backed by pinned FFmpeg. */
#define COBJMACROS
#include <stddef.h>
#include <stdarg.h>
#include <errno.h>
#include <stdlib.h>
#include <string.h>

#include "windef.h"
#include "winbase.h"
#include "objbase.h"
#include "mfapi.h"
#include "mferror.h"
#include "mfidl.h"
#include "mfobjects.h"
#include "mftransform.h"
#include "wine/debug.h"

#include <libavcodec/avcodec.h>
#include <libavutil/error.h>
#include <libavutil/imgutils.h>
#include "pw_wmv.h"
#include "pw_wmv_mft.h"

WINE_DEFAULT_DEBUG_CHANNEL(pwwmv);

struct wmv_decoder
{
    IMFTransform IMFTransform_iface;
    LONG refcount;
    IMFMediaType *input_type;
    IMFMediaType *output_type;
    struct pw_wmv *decoder;
    AVFrame *frame;
    BOOL have_frame;
    LONGLONG input_time;
    LONGLONG input_duration;
};

static const GUID *const input_types[] =
{
    &MFVideoFormat_WMV1, &MFVideoFormat_WMV2, &MFVideoFormat_WMV3, &MFVideoFormat_WVC1,
};

static struct wmv_decoder *impl_from_IMFTransform(IMFTransform *iface)
{
    return CONTAINING_RECORD(iface, struct wmv_decoder, IMFTransform_iface);
}

static enum AVCodecID codec_for_subtype(REFGUID subtype)
{
    if (IsEqualGUID(subtype, &MFVideoFormat_WMV1)) return AV_CODEC_ID_WMV1;
    if (IsEqualGUID(subtype, &MFVideoFormat_WMV2)) return AV_CODEC_ID_WMV2;
    if (IsEqualGUID(subtype, &MFVideoFormat_WMV3)) return AV_CODEC_ID_WMV3;
    if (IsEqualGUID(subtype, &MFVideoFormat_WVC1)) return AV_CODEC_ID_VC1;
    return AV_CODEC_ID_NONE;
}

static void reset_decoder(struct wmv_decoder *decoder)
{
    pw_wmv_close(decoder->decoder);
    decoder->decoder = NULL;
    av_frame_unref(decoder->frame);
    decoder->have_frame = FALSE;
}

static HRESULT open_decoder(struct wmv_decoder *decoder)
{
    GUID subtype;
    UINT64 frame_size;
    BYTE *extra = NULL;
    UINT32 extra_size = 0, width, height;
    char error[160] = "";
    enum AVCodecID codec_id;
    HRESULT hr;
    int ret;

    if (!decoder->input_type || !decoder->output_type)
        return MF_E_TRANSFORM_TYPE_NOT_SET;
    if (FAILED(hr = IMFMediaType_GetGUID(decoder->input_type, &MF_MT_SUBTYPE, &subtype)) ||
            FAILED(hr = IMFMediaType_GetUINT64(decoder->input_type, &MF_MT_FRAME_SIZE, &frame_size)))
        return MF_E_INVALIDMEDIATYPE;
    if ((codec_id = codec_for_subtype(&subtype)) == AV_CODEC_ID_NONE)
        return MF_E_INVALIDMEDIATYPE;
    width = frame_size >> 32;
    height = (UINT32)frame_size;
    if (SUCCEEDED(IMFMediaType_GetBlobSize(decoder->input_type, &MF_MT_USER_DATA, &extra_size)) && extra_size)
    {
        if (!(extra = malloc(extra_size))) return E_OUTOFMEMORY;
        if (FAILED(hr = IMFMediaType_GetBlob(decoder->input_type, &MF_MT_USER_DATA, extra, extra_size, NULL)))
        {
            free(extra);
            return hr;
        }
    }

    reset_decoder(decoder);
    ret = pw_wmv_open(&decoder->decoder, codec_id, width, height, extra, extra_size, error, sizeof(error));
    free(extra);
    if (ret < 0)
    {
        ERR("PWWMV open codec %s %ux%u extradata %u failed: %s (%d)\n",
                avcodec_get_name(codec_id), width, height, extra_size, error, ret);
        return MF_E_INVALIDMEDIATYPE;
    }
    TRACE("PWWMV decoder opened codec %s %ux%u extradata %u\n",
            avcodec_get_name(codec_id), width, height, extra_size);
    return S_OK;
}

static HRESULT WINAPI transform_QueryInterface(IMFTransform *iface, REFIID iid, void **out)
{
    struct wmv_decoder *decoder = impl_from_IMFTransform(iface);
    if (IsEqualGUID(iid, &IID_IUnknown) || IsEqualGUID(iid, &IID_IMFTransform))
    {
        *out = &decoder->IMFTransform_iface;
        IMFTransform_AddRef((IMFTransform *)*out);
        return S_OK;
    }
    *out = NULL;
    return E_NOINTERFACE;
}

static ULONG WINAPI transform_AddRef(IMFTransform *iface)
{
    struct wmv_decoder *decoder = impl_from_IMFTransform(iface);
    return InterlockedIncrement(&decoder->refcount);
}

static ULONG WINAPI transform_Release(IMFTransform *iface)
{
    struct wmv_decoder *decoder = impl_from_IMFTransform(iface);
    ULONG refcount = InterlockedDecrement(&decoder->refcount);
    if (!refcount)
    {
        reset_decoder(decoder);
        if (decoder->frame) av_frame_free(&decoder->frame);
        if (decoder->input_type) IMFMediaType_Release(decoder->input_type);
        if (decoder->output_type) IMFMediaType_Release(decoder->output_type);
        free(decoder);
    }
    return refcount;
}

static HRESULT WINAPI transform_GetStreamLimits(IMFTransform *iface, DWORD *input_min, DWORD *input_max,
        DWORD *output_min, DWORD *output_max)
{
    *input_min = *input_max = *output_min = *output_max = 1;
    return S_OK;
}

static HRESULT WINAPI transform_GetStreamCount(IMFTransform *iface, DWORD *inputs, DWORD *outputs)
{
    *inputs = *outputs = 1;
    return S_OK;
}

static HRESULT WINAPI transform_GetStreamIDs(IMFTransform *iface, DWORD input_size, DWORD *inputs,
        DWORD output_size, DWORD *outputs)
{
    return E_NOTIMPL;
}

static HRESULT WINAPI transform_GetInputStreamInfo(IMFTransform *iface, DWORD id, MFT_INPUT_STREAM_INFO *info)
{
    struct wmv_decoder *decoder = impl_from_IMFTransform(iface);
    if (id) return MF_E_INVALIDSTREAMNUMBER;
    if (!decoder->input_type || !decoder->output_type) return MF_E_TRANSFORM_TYPE_NOT_SET;
    memset(info, 0, sizeof(*info));
    info->cbAlignment = 1;
    return S_OK;
}

static HRESULT WINAPI transform_GetOutputStreamInfo(IMFTransform *iface, DWORD id, MFT_OUTPUT_STREAM_INFO *info)
{
    struct wmv_decoder *decoder = impl_from_IMFTransform(iface);
    UINT64 frame_size;
    if (id) return MF_E_INVALIDSTREAMNUMBER;
    if (!decoder->input_type || !decoder->output_type) return MF_E_TRANSFORM_TYPE_NOT_SET;
    if (FAILED(IMFMediaType_GetUINT64(decoder->output_type, &MF_MT_FRAME_SIZE, &frame_size)))
        return MF_E_INVALIDMEDIATYPE;
    memset(info, 0, sizeof(*info));
    info->cbSize = (DWORD)(((frame_size >> 32) * (frame_size & 0xffffffff) * 3) / 2);
    info->cbAlignment = 1;
    return S_OK;
}

static HRESULT WINAPI transform_GetAttributes(IMFTransform *iface, IMFAttributes **attributes) { return E_NOTIMPL; }
static HRESULT WINAPI transform_GetInputStreamAttributes(IMFTransform *iface, DWORD id, IMFAttributes **attributes) { return E_NOTIMPL; }
static HRESULT WINAPI transform_GetOutputStreamAttributes(IMFTransform *iface, DWORD id, IMFAttributes **attributes) { return E_NOTIMPL; }
static HRESULT WINAPI transform_DeleteInputStream(IMFTransform *iface, DWORD id) { return E_NOTIMPL; }
static HRESULT WINAPI transform_AddInputStreams(IMFTransform *iface, DWORD streams, DWORD *ids) { return E_NOTIMPL; }
static HRESULT WINAPI transform_GetInputAvailableType(IMFTransform *iface, DWORD id, DWORD index, IMFMediaType **type) { return E_NOTIMPL; }

static HRESULT WINAPI transform_GetOutputAvailableType(IMFTransform *iface, DWORD id, DWORD index, IMFMediaType **type)
{
    struct wmv_decoder *decoder = impl_from_IMFTransform(iface);
    HRESULT hr;
    if (id) return MF_E_INVALIDSTREAMNUMBER;
    if (!decoder->input_type) return MF_E_TRANSFORM_TYPE_NOT_SET;
    if (index) return MF_E_NO_MORE_TYPES;
    if (FAILED(hr = MFCreateMediaType(type))) return hr;
    if (FAILED(hr = IMFMediaType_CopyAllItems(decoder->input_type, (IMFAttributes *)*type)) ||
            FAILED(hr = IMFMediaType_SetGUID(*type, &MF_MT_SUBTYPE, &MFVideoFormat_IYUV)))
    {
        IMFMediaType_Release(*type);
        *type = NULL;
    }
    return hr;
}

static HRESULT WINAPI transform_SetInputType(IMFTransform *iface, DWORD id, IMFMediaType *type, DWORD flags)
{
    struct wmv_decoder *decoder = impl_from_IMFTransform(iface);
    GUID major, subtype;
    UINT64 frame_size;
    unsigned int i;
    HRESULT hr;
    if (id) return MF_E_INVALIDSTREAMNUMBER;
    if (!type)
    {
        if (flags & MFT_SET_TYPE_TEST_ONLY) return S_OK;
        reset_decoder(decoder);
        if (decoder->input_type) IMFMediaType_Release(decoder->input_type);
        decoder->input_type = NULL;
        return S_OK;
    }
    if (FAILED(hr = IMFMediaType_GetGUID(type, &MF_MT_MAJOR_TYPE, &major)) ||
            FAILED(hr = IMFMediaType_GetGUID(type, &MF_MT_SUBTYPE, &subtype)) ||
            FAILED(hr = IMFMediaType_GetUINT64(type, &MF_MT_FRAME_SIZE, &frame_size)))
        return MF_E_INVALIDMEDIATYPE;
    if (!IsEqualGUID(&major, &MFMediaType_Video) || codec_for_subtype(&subtype) == AV_CODEC_ID_NONE ||
            !(frame_size >> 32) || !(frame_size & 0xffffffff))
        return MF_E_INVALIDMEDIATYPE;
    for (i = 0; i < ARRAY_SIZE(input_types); ++i)
        if (IsEqualGUID(&subtype, input_types[i])) break;
    if (i == ARRAY_SIZE(input_types)) return MF_E_INVALIDMEDIATYPE;
    if (flags & MFT_SET_TYPE_TEST_ONLY) return S_OK;
    reset_decoder(decoder);
    if (decoder->input_type) IMFMediaType_Release(decoder->input_type);
    decoder->input_type = type;
    IMFMediaType_AddRef(type);
    return S_OK;
}

static HRESULT WINAPI transform_SetOutputType(IMFTransform *iface, DWORD id, IMFMediaType *type, DWORD flags)
{
    struct wmv_decoder *decoder = impl_from_IMFTransform(iface);
    GUID major, subtype;
    HRESULT hr;
    if (id) return MF_E_INVALIDSTREAMNUMBER;
    if (!type)
    {
        if (flags & MFT_SET_TYPE_TEST_ONLY) return S_OK;
        reset_decoder(decoder);
        if (decoder->output_type) IMFMediaType_Release(decoder->output_type);
        decoder->output_type = NULL;
        return S_OK;
    }
    if (!decoder->input_type) return MF_E_TRANSFORM_TYPE_NOT_SET;
    if (FAILED(hr = IMFMediaType_GetGUID(type, &MF_MT_MAJOR_TYPE, &major)) ||
            FAILED(hr = IMFMediaType_GetGUID(type, &MF_MT_SUBTYPE, &subtype)))
        return MF_E_INVALIDMEDIATYPE;
    if (!IsEqualGUID(&major, &MFMediaType_Video) ||
            (!IsEqualGUID(&subtype, &MFVideoFormat_IYUV) && !IsEqualGUID(&subtype, &MFVideoFormat_I420)))
        return MF_E_INVALIDMEDIATYPE;
    if (flags & MFT_SET_TYPE_TEST_ONLY) return S_OK;
    reset_decoder(decoder);
    if (decoder->output_type) IMFMediaType_Release(decoder->output_type);
    decoder->output_type = type;
    IMFMediaType_AddRef(type);
    return open_decoder(decoder);
}

static HRESULT WINAPI transform_GetInputCurrentType(IMFTransform *iface, DWORD id, IMFMediaType **type)
{
    struct wmv_decoder *decoder = impl_from_IMFTransform(iface);
    if (id) return MF_E_INVALIDSTREAMNUMBER;
    if (!type) return E_POINTER;
    if (!decoder->input_type) return MF_E_TRANSFORM_TYPE_NOT_SET;
    *type = decoder->input_type;
    IMFMediaType_AddRef(*type);
    return S_OK;
}

static HRESULT WINAPI transform_GetOutputCurrentType(IMFTransform *iface, DWORD id, IMFMediaType **type)
{
    struct wmv_decoder *decoder = impl_from_IMFTransform(iface);
    if (id) return MF_E_INVALIDSTREAMNUMBER;
    if (!type) return E_POINTER;
    if (!decoder->output_type) return MF_E_TRANSFORM_TYPE_NOT_SET;
    *type = decoder->output_type;
    IMFMediaType_AddRef(*type);
    return S_OK;
}

static HRESULT WINAPI transform_GetInputStatus(IMFTransform *iface, DWORD id, DWORD *flags)
{
    struct wmv_decoder *decoder = impl_from_IMFTransform(iface);
    if (id) return MF_E_INVALIDSTREAMNUMBER;
    *flags = decoder->have_frame ? 0 : MFT_INPUT_STATUS_ACCEPT_DATA;
    return S_OK;
}

static HRESULT WINAPI transform_GetOutputStatus(IMFTransform *iface, DWORD *flags)
{
    struct wmv_decoder *decoder = impl_from_IMFTransform(iface);
    *flags = decoder->have_frame ? MFT_OUTPUT_STATUS_SAMPLE_READY : 0;
    return S_OK;
}

static HRESULT WINAPI transform_SetOutputBounds(IMFTransform *iface, LONGLONG lower, LONGLONG upper) { return E_NOTIMPL; }
static HRESULT WINAPI transform_ProcessEvent(IMFTransform *iface, DWORD id, IMFMediaEvent *event) { return E_NOTIMPL; }

static HRESULT WINAPI transform_ProcessMessage(IMFTransform *iface, MFT_MESSAGE_TYPE message, ULONG_PTR param)
{
    struct wmv_decoder *decoder = impl_from_IMFTransform(iface);
    if (!decoder->decoder) return S_OK;
    if (message == MFT_MESSAGE_COMMAND_FLUSH)
    {
        pw_wmv_flush(decoder->decoder);
        av_frame_unref(decoder->frame);
        decoder->have_frame = FALSE;
    }
    else if (message == MFT_MESSAGE_COMMAND_DRAIN || message == MFT_MESSAGE_NOTIFY_END_OF_STREAM)
        pw_wmv_drain(decoder->decoder);
    return S_OK;
}

static HRESULT WINAPI transform_ProcessInput(IMFTransform *iface, DWORD id, IMFSample *sample, DWORD flags)
{
    struct wmv_decoder *decoder = impl_from_IMFTransform(iface);
    IMFMediaBuffer *buffer;
    BYTE *data;
    DWORD length;
    HRESULT hr;
    LONGLONG time = AV_NOPTS_VALUE, duration = 0;
    int ret;

    if (id) return MF_E_INVALIDSTREAMNUMBER;
    if (!decoder->decoder) return MF_E_TRANSFORM_TYPE_NOT_SET;
    if (decoder->have_frame) return MF_E_NOTACCEPTING;
    if (FAILED(hr = IMFSample_ConvertToContiguousBuffer(sample, &buffer))) return hr;
    if (SUCCEEDED(hr = IMFMediaBuffer_Lock(buffer, &data, NULL, &length)))
    {
        IMFSample_GetSampleTime(sample, &time);
        IMFSample_GetSampleDuration(sample, &duration);
        ret = pw_wmv_decode(decoder->decoder, data, length, time, duration);
        IMFMediaBuffer_Unlock(buffer);
        if (ret == AVERROR(EAGAIN))
        {
            ret = pw_wmv_receive(decoder->decoder, decoder->frame);
            if (ret >= 0)
            {
                decoder->have_frame = TRUE;
                hr = MF_E_NOTACCEPTING;
            }
            else
            {
                WARN("PWWMV packet backpressure without a pending frame (%d)\n", ret);
                hr = E_FAIL;
            }
        }
        else if (ret < 0)
        {
            char error[120];
            av_strerror(ret, error, sizeof(error));
            WARN("PWWMV packet size %lu at %I64d rejected: %s (%d)\n", length, time, error, ret);
            hr = E_FAIL;
        }
        else
        {
            decoder->input_time = time;
            decoder->input_duration = duration;
            ret = pw_wmv_receive(decoder->decoder, decoder->frame);
            if (ret >= 0) decoder->have_frame = TRUE;
            else if (ret != AVERROR(EAGAIN) && ret != AVERROR_EOF)
            {
                char error[120];
                av_strerror(ret, error, sizeof(error));
                WARN("PWWMV receive failed: %s (%d)\n", error, ret);
                hr = E_FAIL;
            }
        }
    }
    IMFMediaBuffer_Release(buffer);
    return hr;
}

static HRESULT WINAPI transform_ProcessOutput(IMFTransform *iface, DWORD flags, DWORD count,
        MFT_OUTPUT_DATA_BUFFER *samples, DWORD *status)
{
    struct wmv_decoder *decoder = impl_from_IMFTransform(iface);
    IMFMediaBuffer *buffer;
    BYTE *data;
    DWORD capacity;
    int size, ret;
    HRESULT hr;
    LONGLONG time;

    if (count != 1) return E_INVALIDARG;
    if (!decoder->decoder) return MF_E_TRANSFORM_TYPE_NOT_SET;
    *status = samples->dwStatus = 0;
    if (!decoder->have_frame)
    {
        ret = pw_wmv_receive(decoder->decoder, decoder->frame);
        if (ret == AVERROR(EAGAIN) || ret == AVERROR_EOF) return MF_E_TRANSFORM_NEED_MORE_INPUT;
        if (ret < 0) return E_FAIL;
        decoder->have_frame = TRUE;
    }
    if (!samples->pSample)
    {
        samples->dwStatus = MFT_OUTPUT_DATA_BUFFER_NO_SAMPLE;
        return MF_E_TRANSFORM_NEED_MORE_INPUT;
    }
    if (decoder->frame->format != AV_PIX_FMT_YUV420P && decoder->frame->format != AV_PIX_FMT_YUVJ420P)
    {
        ERR("PWWMV unsupported output pixel format %s\n", av_get_pix_fmt_name(decoder->frame->format));
        return MF_E_INVALIDMEDIATYPE;
    }
    if (FAILED(hr = IMFSample_ConvertToContiguousBuffer(samples->pSample, &buffer))) return hr;
    if (SUCCEEDED(hr = IMFMediaBuffer_Lock(buffer, &data, &capacity, NULL)))
    {
        size = av_image_copy_to_buffer(data, capacity, (const uint8_t * const *)decoder->frame->data,
                decoder->frame->linesize, decoder->frame->format, decoder->frame->width,
                decoder->frame->height, 1);
        IMFMediaBuffer_Unlock(buffer);
        if (size < 0)
            hr = size == AVERROR(EINVAL) ? MF_E_INVALIDMEDIATYPE : MF_E_BUFFERTOOSMALL;
        else
        {
            IMFMediaBuffer_SetCurrentLength(buffer, size);
            time = decoder->frame->pts != AV_NOPTS_VALUE ? decoder->frame->pts : decoder->input_time;
            if (time != AV_NOPTS_VALUE) IMFSample_SetSampleTime(samples->pSample, time);
            if (decoder->input_duration > 0) IMFSample_SetSampleDuration(samples->pSample, decoder->input_duration);
            decoder->have_frame = FALSE;
            av_frame_unref(decoder->frame);
        }
    }
    IMFMediaBuffer_Release(buffer);
    return hr;
}

static const IMFTransformVtbl transform_vtbl =
{
    transform_QueryInterface, transform_AddRef, transform_Release,
    transform_GetStreamLimits, transform_GetStreamCount, transform_GetStreamIDs,
    transform_GetInputStreamInfo, transform_GetOutputStreamInfo, transform_GetAttributes,
    transform_GetInputStreamAttributes, transform_GetOutputStreamAttributes,
    transform_DeleteInputStream, transform_AddInputStreams, transform_GetInputAvailableType,
    transform_GetOutputAvailableType, transform_SetInputType, transform_SetOutputType,
    transform_GetInputCurrentType, transform_GetOutputCurrentType, transform_GetInputStatus,
    transform_GetOutputStatus, transform_SetOutputBounds, transform_ProcessEvent,
    transform_ProcessMessage, transform_ProcessInput, transform_ProcessOutput,
};

static HRESULT create_decoder(IUnknown **out)
{
    struct wmv_decoder *decoder;
    if (!(decoder = calloc(1, sizeof(*decoder)))) return E_OUTOFMEMORY;
    decoder->IMFTransform_iface.lpVtbl = &transform_vtbl;
    decoder->refcount = 1;
    decoder->input_time = AV_NOPTS_VALUE;
    if (!(decoder->frame = av_frame_alloc()))
    {
        free(decoder);
        return E_OUTOFMEMORY;
    }
    *out = (IUnknown *)&decoder->IMFTransform_iface;
    return S_OK;
}

HRESULT WINAPI pw_create_wmv_decoder(IUnknown *outer, REFIID riid, void **out)
{
    IUnknown *unknown;
    HRESULT hr;
    if (outer && !IsEqualGUID(riid, &IID_IUnknown)) return E_NOINTERFACE;
    *out = NULL;
    if (FAILED(hr = create_decoder(&unknown))) return hr;
    hr = IUnknown_QueryInterface(unknown, riid, out);
    IUnknown_Release(unknown);
    return hr;
}
