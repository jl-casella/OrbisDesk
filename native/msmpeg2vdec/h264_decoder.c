/* H.264 Decoder MF Transform
 *
 * Copyright 2022 Rémi Bernon for CodeWeavers
 * Copyright 2023 Shaun Ren for CodeWeavers
 *
 * This library is free software; you can redistribute it and/or
 * modify it under the terms of the GNU Lesser General Public
 * License as published by the Free Software Foundation; either
 * version 2.1 of the License, or (at your option) any later version.
 *
 * This library is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the GNU
 * Lesser General Public License for more details.
 *
 * You should have received a copy of the GNU Lesser General Public
 * License along with this library; if not, write to the Free Software
 * Foundation, Inc., 51 Franklin St, Fifth Floor, Boston, MA 02110-1301, USA
 */

/* OrbisDesk: CLSID_MSH264DecoderMFT with FFmpeg's libavcodec (pw_h264.h). Wine's msmpeg2vdec.dll creates
 * winegstreamer's decoder, and the PS4 runtime has no GStreamer, so programs that decode H.264 with this transform
 * themselves got no decoder (World's End Club: "h264_decoder_create GStreamer doesn't support H.264 decoding", then a
 * read through a null IMFTransform). The media types, attributes and stream info are those of Wine's
 * dlls/winegstreamer/video_decoder.c (wine-mirror 490f6d5d), which its tests check against Windows; the decoding,
 * the queues and the frame copies are new. Messages start with "PWH264". */

#define COBJMACROS
#include <stdarg.h>
#include <stdlib.h>
#include <string.h>

#include "windef.h"
#include "winbase.h"
#include "mfapi.h"
#include "mferror.h"
#include "mfidl.h"
#include "mfobjects.h"
#include "mftransform.h"
#include "wine/debug.h"

#include "initguid.h"
#include "codecapi.h"

#include <libavutil/error.h>
#include <libavutil/pixdesc.h>
#include "pw_h264.h"

WINE_DEFAULT_DEBUG_CHANNEL(mfplat);

/* missing in Wine's mfapi.h */
DEFINE_GUID(MFSampleExtension_Interlaced, 0xb1d5830a, 0xdeb8, 0x40e3, 0x90, 0xfa, 0x38, 0x99, 0x43, 0x71, 0x64, 0x61);
DEFINE_GUID(MFSampleExtension_BottomFieldFirst, 0x941ce0a3, 0x6ae3, 0x4dda, 0x9a, 0x08, 0xa6, 0x42, 0x98, 0x34, 0x06, 0x17);

/* frames decoded at the same time, when the program did not ask for low latency */
#define MAX_THREADS 4

static const GUID *const input_types[] =
{
    &MFVideoFormat_H264,
    &MFVideoFormat_H264_ES,
};

static const struct
{
    const GUID *subtype;
    enum pw_h264_format format;
}
output_types[] =
{
    {&MFVideoFormat_NV12, PW_H264_NV12},
    {&MFVideoFormat_YV12, PW_H264_YV12},
    {&MFVideoFormat_IYUV, PW_H264_I420},
    {&MFVideoFormat_I420, PW_H264_I420},
    {&MFVideoFormat_YUY2, PW_H264_YUY2},
};

struct h264_decoder
{
    IMFTransform IMFTransform_iface;
    LONG refcount;
    CRITICAL_SECTION cs;

    IMFAttributes *attributes;
    IMFAttributes *output_attributes;
    IMFMediaType *input_type;
    IMFMediaType *output_type;
    /* what the stream is known to be: the input type's frame size, then the decoded frames' */
    IMFMediaType *stream_type;
    MFT_OUTPUT_STREAM_INFO output_info;

    struct pw_h264 *decoder;
    AVFrame *frame;
    BOOL have_frame;
    BOOL stream_known;     /* stream_type is that of decoded frames */
    BOOL subtype_changed;  /* the program chose another subtype after that: Windows answers with a stream change */
    unsigned int errors;
    LONGLONG next_time;

    IMFVideoSampleAllocatorEx *allocator;
    BOOL allocator_initialized;
};

static struct h264_decoder *impl_from_IMFTransform(IMFTransform *iface)
{
    return CONTAINING_RECORD(iface, struct h264_decoder, IMFTransform_iface);
}

static int find_output_type(const GUID *subtype)
{
    unsigned int i;

    for (i = 0; i < ARRAY_SIZE(output_types); ++i)
        if (IsEqualGUID(subtype, output_types[i].subtype)) return i;
    return -1;
}

static HRESULT get_frame_size(IMFMediaType *type, UINT32 *width, UINT32 *height)
{
    UINT64 size;
    HRESULT hr;

    if (FAILED(hr = IMFMediaType_GetUINT64(type, &MF_MT_FRAME_SIZE, &size))) return hr;
    *width = size >> 32;
    *height = size;
    return S_OK;
}

static void drop_frame(struct h264_decoder *decoder)
{
    av_frame_unref(decoder->frame);
    decoder->have_frame = FALSE;
}

static void close_decoder(struct h264_decoder *decoder)
{
    pw_h264_close(decoder->decoder);
    decoder->decoder = NULL;
    drop_frame(decoder);
    decoder->stream_known = decoder->subtype_changed = FALSE;
    decoder->errors = 0;
    decoder->next_time = AV_NOPTS_VALUE;
}

static void uninit_allocator(struct h264_decoder *decoder)
{
    IMFVideoSampleAllocatorEx_UninitializeSampleAllocator(decoder->allocator);
    decoder->allocator_initialized = FALSE;
}

/* The parameter sets the program gave apart from the samples. Only Annex-B ones: the samples are Annex-B too. */
static void get_sequence_header(IMFMediaType *type, BYTE **data, UINT32 *size)
{
    *data = NULL;
    *size = 0;
    if (FAILED(IMFMediaType_GetAllocatedBlob(type, &MF_MT_MPEG_SEQUENCE_HEADER, data, size))) return;
    if (*size > 4 && !(*data)[0] && !(*data)[1] && ((*data)[2] == 1 || (!(*data)[2] && (*data)[3] == 1))) return;
    if (*size) WARN("PWH264 sequence header of %u bytes is not Annex-B, ignored\n", *size);
    CoTaskMemFree(*data);
    *data = NULL;
    *size = 0;
}

static HRESULT open_decoder(struct h264_decoder *decoder)
{
    UINT32 low_latency = 0, size;
    SYSTEM_INFO system;
    BYTE *header;
    int ret;

    if (FAILED(IMFAttributes_GetUINT32(decoder->attributes, &MF_LOW_LATENCY, &low_latency))) low_latency = 0;
    get_sequence_header(decoder->input_type, &header, &size);
    GetSystemInfo(&system);
    ret = pw_h264_open(&decoder->decoder, header, size, !!low_latency, min(system.dwNumberOfProcessors, MAX_THREADS));
    CoTaskMemFree(header);
    if (ret < 0)
    {
        ERR("PWH264 libavcodec cannot open its H.264 decoder: %s (%d)\n", av_err2str(ret), ret);
        return ret == AVERROR(ENOMEM) ? E_OUTOFMEMORY : E_FAIL;
    }
    TRACE("PWH264 decoder open, low latency %u, sequence header %u bytes\n", low_latency, size);
    return S_OK;
}

static HRESULT WINAPI transform_QueryInterface(IMFTransform *iface, REFIID iid, void **out)
{
    TRACE("iface %p, iid %s, out %p.\n", iface, debugstr_guid(iid), out);

    if (IsEqualGUID(iid, &IID_IUnknown) || IsEqualGUID(iid, &IID_IMFTransform))
    {
        IMFTransform_AddRef(iface);
        *out = iface;
        return S_OK;
    }
    *out = NULL;
    WARN("%s not implemented, returning E_NOINTERFACE.\n", debugstr_guid(iid));
    return E_NOINTERFACE;
}

static ULONG WINAPI transform_AddRef(IMFTransform *iface)
{
    struct h264_decoder *decoder = impl_from_IMFTransform(iface);

    return InterlockedIncrement(&decoder->refcount);
}

static void destroy_decoder(struct h264_decoder *decoder)
{
    if (decoder->frame) close_decoder(decoder);
    av_frame_free(&decoder->frame);
    if (decoder->allocator) IMFVideoSampleAllocatorEx_Release(decoder->allocator);
    if (decoder->input_type) IMFMediaType_Release(decoder->input_type);
    if (decoder->output_type) IMFMediaType_Release(decoder->output_type);
    if (decoder->stream_type) IMFMediaType_Release(decoder->stream_type);
    if (decoder->output_attributes) IMFAttributes_Release(decoder->output_attributes);
    if (decoder->attributes) IMFAttributes_Release(decoder->attributes);
    DeleteCriticalSection(&decoder->cs);
    free(decoder);
}

static ULONG WINAPI transform_Release(IMFTransform *iface)
{
    struct h264_decoder *decoder = impl_from_IMFTransform(iface);
    ULONG refcount = InterlockedDecrement(&decoder->refcount);

    if (!refcount) destroy_decoder(decoder);
    return refcount;
}

static HRESULT WINAPI transform_GetStreamLimits(IMFTransform *iface, DWORD *input_minimum, DWORD *input_maximum,
        DWORD *output_minimum, DWORD *output_maximum)
{
    *input_minimum = *input_maximum = *output_minimum = *output_maximum = 1;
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
    TRACE("iface %p, id %#lx, info %p.\n", iface, id, info);

    memset(info, 0, sizeof(*info));
    info->dwFlags = MFT_INPUT_STREAM_WHOLE_SAMPLES | MFT_INPUT_STREAM_SINGLE_SAMPLE_PER_BUFFER
            | MFT_INPUT_STREAM_FIXED_SAMPLE_SIZE;
    info->cbSize = 0x1000;
    return S_OK;
}

static HRESULT WINAPI transform_GetOutputStreamInfo(IMFTransform *iface, DWORD id, MFT_OUTPUT_STREAM_INFO *info)
{
    struct h264_decoder *decoder = impl_from_IMFTransform(iface);

    TRACE("iface %p, id %#lx, info %p.\n", iface, id, info);

    EnterCriticalSection(&decoder->cs);
    *info = decoder->output_info;
    LeaveCriticalSection(&decoder->cs);
    return S_OK;
}

static HRESULT WINAPI transform_GetAttributes(IMFTransform *iface, IMFAttributes **attributes)
{
    struct h264_decoder *decoder = impl_from_IMFTransform(iface);

    TRACE("iface %p, attributes %p.\n", iface, attributes);

    if (!attributes) return E_POINTER;
    IMFAttributes_AddRef((*attributes = decoder->attributes));
    return S_OK;
}

static HRESULT WINAPI transform_GetInputStreamAttributes(IMFTransform *iface, DWORD id, IMFAttributes **attributes)
{
    return E_NOTIMPL;
}

static HRESULT WINAPI transform_GetOutputStreamAttributes(IMFTransform *iface, DWORD id, IMFAttributes **attributes)
{
    struct h264_decoder *decoder = impl_from_IMFTransform(iface);

    TRACE("iface %p, id %#lx, attributes %p.\n", iface, id, attributes);

    if (!attributes) return E_POINTER;
    if (id) return MF_E_INVALIDSTREAMNUMBER;
    IMFAttributes_AddRef((*attributes = decoder->output_attributes));
    return S_OK;
}

static HRESULT WINAPI transform_DeleteInputStream(IMFTransform *iface, DWORD id)
{
    return E_NOTIMPL;
}

static HRESULT WINAPI transform_AddInputStreams(IMFTransform *iface, DWORD streams, DWORD *ids)
{
    return E_NOTIMPL;
}

static HRESULT WINAPI transform_GetInputAvailableType(IMFTransform *iface, DWORD id, DWORD index, IMFMediaType **type)
{
    TRACE("iface %p, id %#lx, index %#lx, type %p.\n", iface, id, index, type);

    *type = NULL;
    if (index >= ARRAY_SIZE(input_types)) return MF_E_NO_MORE_TYPES;
    return MFCreateVideoMediaTypeFromSubtype(input_types[index], (IMFVideoMediaType **)type);
}

static HRESULT copy_aperture(IMFMediaType *src, IMFMediaType *dst, const GUID *key, UINT32 width, UINT32 height)
{
    MFVideoArea aperture;
    UINT32 size;

    if (FAILED(IMFMediaType_GetBlob(src, key, (BYTE *)&aperture, sizeof(aperture), &size)))
    {
        memset(&aperture, 0, sizeof(aperture));
        aperture.Area.cx = width;
        aperture.Area.cy = height;
    }
    return IMFMediaType_SetBlob(dst, key, (BYTE *)&aperture, sizeof(aperture));
}

/* The complete output type of a subtype. current (the type the program set) wins where it says something. */
static HRESULT create_output_media_type(struct h264_decoder *decoder, const GUID *subtype, IMFMediaType *current,
        IMFMediaType **out)
{
    static const struct
    {
        const GUID *key;
        UINT32 value;
    }
    defaults[] =
    {
        {&MF_MT_INTERLACE_MODE, MFVideoInterlace_MixedInterlaceOrProgressive},
        {&MF_MT_ALL_SAMPLES_INDEPENDENT, 1},
        {&MF_MT_VIDEO_ROTATION, 0},
        {&MF_MT_FIXED_SIZE_SAMPLES, 1},
    };
    IMFMediaType *stream_type = current ? current : decoder->stream_type, *type;
    UINT32 value, width = 1920, height = 1080, i;
    IMFVideoMediaType *video_type;
    LONG stride;
    UINT64 ratio;
    HRESULT hr;

    *out = NULL;
    if (FAILED(hr = MFCreateVideoMediaTypeFromSubtype(subtype, &video_type))) return hr;
    type = (IMFMediaType *)video_type;

    get_frame_size(stream_type, &width, &height);
    if (FAILED(hr = IMFMediaType_SetUINT64(type, &MF_MT_FRAME_SIZE, (UINT64)width << 32 | height))) goto done;
    if (FAILED(IMFMediaType_GetUINT64(stream_type, &MF_MT_FRAME_RATE, &ratio))) ratio = (UINT64)30000 << 32 | 1001;
    if (FAILED(hr = IMFMediaType_SetUINT64(type, &MF_MT_FRAME_RATE, ratio))) goto done;
    if (FAILED(IMFMediaType_GetUINT64(stream_type, &MF_MT_PIXEL_ASPECT_RATIO, &ratio))) ratio = (UINT64)1 << 32 | 1;
    if (FAILED(hr = IMFMediaType_SetUINT64(type, &MF_MT_PIXEL_ASPECT_RATIO, ratio))) goto done;

    if ((!current || FAILED(IMFMediaType_GetUINT32(current, &MF_MT_SAMPLE_SIZE, &value)))
            && FAILED(hr = MFCalculateImageSize(subtype, width, height, &value)))
        goto done;
    if (FAILED(hr = IMFMediaType_SetUINT32(type, &MF_MT_SAMPLE_SIZE, value))) goto done;

    if ((!current || FAILED(IMFMediaType_GetUINT32(current, &MF_MT_DEFAULT_STRIDE, (UINT32 *)&stride)))
            && FAILED(hr = MFGetStrideForBitmapInfoHeader(subtype->Data1, width, &stride)))
        goto done;
    if (FAILED(hr = IMFMediaType_SetUINT32(type, &MF_MT_DEFAULT_STRIDE, abs(stride)))) goto done;

    if (FAILED(IMFMediaType_GetUINT32(stream_type, &MF_MT_VIDEO_NOMINAL_RANGE, &value))) value = MFNominalRange_Wide;
    if (FAILED(hr = IMFMediaType_SetUINT32(type, &MF_MT_VIDEO_NOMINAL_RANGE, value))) goto done;

    for (i = 0; i < ARRAY_SIZE(defaults); ++i)
    {
        if (!decoder->output_type || FAILED(IMFMediaType_GetUINT32(decoder->output_type, defaults[i].key, &value)))
            value = defaults[i].value;
        if (FAILED(hr = IMFMediaType_SetUINT32(type, defaults[i].key, value))) goto done;
    }

    if (SUCCEEDED(hr = copy_aperture(stream_type, type, &MF_MT_MINIMUM_DISPLAY_APERTURE, width, height))
            && SUCCEEDED(hr = copy_aperture(stream_type, type, &MF_MT_GEOMETRIC_APERTURE, width, height)))
        hr = copy_aperture(stream_type, type, &MF_MT_PAN_SCAN_APERTURE, width, height);

done:
    if (SUCCEEDED(hr)) *out = type;
    else IMFMediaType_Release(type);
    return hr;
}

static HRESULT WINAPI transform_GetOutputAvailableType(IMFTransform *iface, DWORD id, DWORD index, IMFMediaType **type)
{
    struct h264_decoder *decoder = impl_from_IMFTransform(iface);
    HRESULT hr;

    TRACE("iface %p, id %#lx, index %#lx, type %p.\n", iface, id, index, type);

    *type = NULL;
    EnterCriticalSection(&decoder->cs);
    if (!decoder->input_type) hr = MF_E_TRANSFORM_TYPE_NOT_SET;
    else if (index >= ARRAY_SIZE(output_types)) hr = MF_E_NO_MORE_TYPES;
    else hr = create_output_media_type(decoder, output_types[index].subtype, NULL, type);
    LeaveCriticalSection(&decoder->cs);
    return hr;
}

/* the largest image of any output type */
static HRESULT update_output_info_size(struct h264_decoder *decoder, UINT32 width, UINT32 height)
{
    UINT32 i, size, largest = 0;
    HRESULT hr;

    for (i = 0; i < ARRAY_SIZE(output_types); ++i)
    {
        if (FAILED(hr = MFCalculateImageSize(output_types[i].subtype, width, height, &size))) return hr;
        largest = max(largest, size);
    }
    decoder->output_info.cbSize = largest;
    return S_OK;
}

static void set_type(IMFMediaType **member, IMFMediaType *type)
{
    if (type) IMFMediaType_AddRef(type);
    if (*member) IMFMediaType_Release(*member);
    *member = type;
}

static HRESULT set_input_type(struct h264_decoder *decoder, IMFMediaType *type)
{
    IMFMediaType *stream_type;
    UINT32 width, height;
    HRESULT hr;

    close_decoder(decoder);
    uninit_allocator(decoder);
    set_type(&decoder->output_type, NULL);
    set_type(&decoder->input_type, NULL);
    if (!type) return S_OK;

    if (FAILED(hr = MFCreateMediaType(&stream_type))) return hr;
    if (SUCCEEDED(get_frame_size(type, &width, &height)) && width && height)
    {
        if (SUCCEEDED(hr = update_output_info_size(decoder, width, height)))
            hr = IMFMediaType_SetUINT64(stream_type, &MF_MT_FRAME_SIZE, (UINT64)width << 32 | height);
    }
    if (SUCCEEDED(hr))
    {
        set_type(&decoder->stream_type, stream_type);
        set_type(&decoder->input_type, type);
    }
    IMFMediaType_Release(stream_type);
    return hr;
}

static HRESULT WINAPI transform_SetInputType(IMFTransform *iface, DWORD id, IMFMediaType *type, DWORD flags)
{
    struct h264_decoder *decoder = impl_from_IMFTransform(iface);
    GUID major, subtype;
    unsigned int i;
    HRESULT hr;

    TRACE("iface %p, id %#lx, type %p, flags %#lx.\n", iface, id, type, flags);

    if (id) return MF_E_INVALIDSTREAMNUMBER;
    if (type)
    {
        if (FAILED(IMFMediaType_GetGUID(type, &MF_MT_MAJOR_TYPE, &major))
                || FAILED(IMFMediaType_GetGUID(type, &MF_MT_SUBTYPE, &subtype)))
            return E_INVALIDARG;
        if (!IsEqualGUID(&major, &MFMediaType_Video)) return MF_E_INVALIDMEDIATYPE;
        for (i = 0; i < ARRAY_SIZE(input_types); ++i)
            if (IsEqualGUID(&subtype, input_types[i])) break;
        if (i == ARRAY_SIZE(input_types)) return MF_E_INVALIDMEDIATYPE;
    }
    if (flags & MFT_SET_TYPE_TEST_ONLY) return S_OK;

    EnterCriticalSection(&decoder->cs);
    hr = set_input_type(decoder, type);
    LeaveCriticalSection(&decoder->cs);
    return hr;
}

static HRESULT set_output_type(struct h264_decoder *decoder, IMFMediaType *type, DWORD flags)
{
    UINT32 width, height, stream_width, stream_height;
    GUID major, subtype, previous;
    HRESULT hr;

    if (!type)
    {
        if (!(flags & MFT_SET_TYPE_TEST_ONLY))
        {
            close_decoder(decoder);
            set_type(&decoder->output_type, NULL);
        }
        return S_OK;
    }
    if (!decoder->input_type) return MF_E_TRANSFORM_TYPE_NOT_SET;
    if (FAILED(hr = IMFMediaType_GetGUID(type, &MF_MT_MAJOR_TYPE, &major))
            || FAILED(hr = IMFMediaType_GetGUID(type, &MF_MT_SUBTYPE, &subtype)))
        return hr;
    if (!IsEqualGUID(&major, &MFMediaType_Video) || find_output_type(&subtype) < 0
            || FAILED(get_frame_size(type, &width, &height)))
        return MF_E_INVALIDMEDIATYPE;
    if (SUCCEEDED(get_frame_size(decoder->stream_type, &stream_width, &stream_height))
            && (width != stream_width || height != stream_height))
        return MF_E_INVALIDMEDIATYPE;
    if (flags & MFT_SET_TYPE_TEST_ONLY) return S_OK;

    if (decoder->stream_known && decoder->output_type
            && SUCCEEDED(IMFMediaType_GetGUID(decoder->output_type, &MF_MT_SUBTYPE, &previous))
            && !IsEqualGUID(&previous, &subtype))
        decoder->subtype_changed = TRUE;
    set_type(&decoder->output_type, type);
    uninit_allocator(decoder);
    return S_OK;
}

static HRESULT WINAPI transform_SetOutputType(IMFTransform *iface, DWORD id, IMFMediaType *type, DWORD flags)
{
    struct h264_decoder *decoder = impl_from_IMFTransform(iface);
    HRESULT hr;

    TRACE("iface %p, id %#lx, type %p, flags %#lx.\n", iface, id, type, flags);

    if (id) return MF_E_INVALIDSTREAMNUMBER;
    EnterCriticalSection(&decoder->cs);
    hr = set_output_type(decoder, type, flags);
    LeaveCriticalSection(&decoder->cs);
    return hr;
}

static HRESULT WINAPI transform_GetInputCurrentType(IMFTransform *iface, DWORD id, IMFMediaType **type)
{
    struct h264_decoder *decoder = impl_from_IMFTransform(iface);
    HRESULT hr;

    TRACE("iface %p, id %#lx, type %p\n", iface, id, type);

    if (id) return MF_E_INVALIDSTREAMNUMBER;
    EnterCriticalSection(&decoder->cs);
    if (!decoder->input_type) hr = MF_E_TRANSFORM_TYPE_NOT_SET;
    else if (SUCCEEDED(hr = MFCreateMediaType(type))
            && FAILED(hr = IMFMediaType_CopyAllItems(decoder->input_type, (IMFAttributes *)*type)))
    {
        IMFMediaType_Release(*type);
        *type = NULL;
    }
    LeaveCriticalSection(&decoder->cs);
    return hr;
}

static HRESULT WINAPI transform_GetOutputCurrentType(IMFTransform *iface, DWORD id, IMFMediaType **type)
{
    struct h264_decoder *decoder = impl_from_IMFTransform(iface);
    GUID subtype;
    HRESULT hr;

    TRACE("iface %p, id %#lx, type %p\n", iface, id, type);

    if (id) return MF_E_INVALIDSTREAMNUMBER;
    EnterCriticalSection(&decoder->cs);
    if (!decoder->output_type) hr = MF_E_TRANSFORM_TYPE_NOT_SET;
    else if (SUCCEEDED(hr = IMFMediaType_GetGUID(decoder->output_type, &MF_MT_SUBTYPE, &subtype)))
        hr = create_output_media_type(decoder, &subtype, decoder->output_type, type);
    LeaveCriticalSection(&decoder->cs);
    return hr;
}

static HRESULT WINAPI transform_GetInputStatus(IMFTransform *iface, DWORD id, DWORD *flags)
{
    struct h264_decoder *decoder = impl_from_IMFTransform(iface);
    HRESULT hr = S_OK;

    TRACE("iface %p, id %#lx, flags %p.\n", iface, id, flags);

    if (id) return MF_E_INVALIDSTREAMNUMBER;
    EnterCriticalSection(&decoder->cs);
    /* Windows says so with a full queue too */
    if (decoder->output_type) *flags = MFT_INPUT_STATUS_ACCEPT_DATA;
    else hr = MF_E_TRANSFORM_TYPE_NOT_SET;
    LeaveCriticalSection(&decoder->cs);
    return hr;
}

static HRESULT WINAPI transform_GetOutputStatus(IMFTransform *iface, DWORD *flags)
{
    return E_NOTIMPL;
}

static HRESULT WINAPI transform_SetOutputBounds(IMFTransform *iface, LONGLONG lower, LONGLONG upper)
{
    return E_NOTIMPL;
}

static HRESULT WINAPI transform_ProcessEvent(IMFTransform *iface, DWORD id, IMFMediaEvent *event)
{
    return E_NOTIMPL;
}

static HRESULT process_message(struct h264_decoder *decoder, MFT_MESSAGE_TYPE message, ULONG_PTR param)
{
    HRESULT hr;

    switch (message)
    {
    case MFT_MESSAGE_SET_D3D_MANAGER:
        /* the frames are decoded by the CPU and copied to surfaces of the program's device */
        if (FAILED(hr = IMFVideoSampleAllocatorEx_SetDirectXManager(decoder->allocator, (IUnknown *)param))) return hr;
        uninit_allocator(decoder);
        if (param) decoder->output_info.dwFlags |= MFT_OUTPUT_STREAM_PROVIDES_SAMPLES;
        else decoder->output_info.dwFlags &= ~MFT_OUTPUT_STREAM_PROVIDES_SAMPLES;
        return S_OK;

    case MFT_MESSAGE_COMMAND_DRAIN:
        if (!decoder->output_type) return MF_E_TRANSFORM_TYPE_NOT_SET;
        if (decoder->decoder) pw_h264_push_drain(decoder->decoder);
        return S_OK;

    case MFT_MESSAGE_COMMAND_FLUSH:
        if (!decoder->output_type) return MF_E_TRANSFORM_TYPE_NOT_SET;
        if (decoder->decoder) pw_h264_flush(decoder->decoder);
        drop_frame(decoder);
        decoder->next_time = AV_NOPTS_VALUE;
        return S_OK;

    case MFT_MESSAGE_NOTIFY_START_OF_STREAM:
        decoder->next_time = AV_NOPTS_VALUE;
        return S_OK;

    default:
        TRACE("Ignoring message %#x.\n", message);
        return S_OK;
    }
}

static HRESULT WINAPI transform_ProcessMessage(IMFTransform *iface, MFT_MESSAGE_TYPE message, ULONG_PTR param)
{
    struct h264_decoder *decoder = impl_from_IMFTransform(iface);
    HRESULT hr;

    TRACE("iface %p, message %#x, param %Ix.\n", iface, message, param);

    EnterCriticalSection(&decoder->cs);
    hr = process_message(decoder, message, param);
    LeaveCriticalSection(&decoder->cs);
    return hr;
}

static HRESULT WINAPI transform_ProcessInput(IMFTransform *iface, DWORD id, IMFSample *sample, DWORD flags)
{
    struct h264_decoder *decoder = impl_from_IMFTransform(iface);
    LONGLONG time, duration;
    IMFMediaBuffer *buffer;
    DWORD length;
    BYTE *data;
    HRESULT hr;
    int ret;

    TRACE("iface %p, id %#lx, sample %p, flags %#lx.\n", iface, id, sample, flags);

    if (id) return MF_E_INVALIDSTREAMNUMBER;
    if (!sample) return E_INVALIDARG;

    EnterCriticalSection(&decoder->cs);
    if (!decoder->output_type) hr = MF_E_TRANSFORM_TYPE_NOT_SET;
    else hr = decoder->decoder ? S_OK : open_decoder(decoder);

    if (SUCCEEDED(hr) && SUCCEEDED(hr = IMFSample_ConvertToContiguousBuffer(sample, &buffer)))
    {
        if (SUCCEEDED(hr = IMFMediaBuffer_Lock(buffer, &data, NULL, &length)))
        {
            if (FAILED(IMFSample_GetSampleTime(sample, &time))) time = AV_NOPTS_VALUE;
            if (FAILED(IMFSample_GetSampleDuration(sample, &duration))) duration = 0;
            ret = pw_h264_push(decoder->decoder, data, length, time, duration);
            IMFMediaBuffer_Unlock(buffer);
            if (ret == AVERROR(EAGAIN)) hr = MF_E_NOTACCEPTING;
            else if (ret < 0) hr = ret == AVERROR(ENOMEM) ? E_OUTOFMEMORY : E_INVALIDARG;
        }
        IMFMediaBuffer_Release(buffer);
    }
    LeaveCriticalSection(&decoder->cs);
    return hr;
}

/* Is the frame's size, cropping or range different from what the program was told? Then tell it. */
static HRESULT check_stream_change(struct h264_decoder *decoder)
{
    const AVFrame *frame = decoder->frame;
    MFVideoArea aperture = {{0}}, previous;
    UINT32 width = 0, height = 0, size, range, previous_range;
    IMFMediaType *type;
    UINT64 ratio;
    HRESULT hr;

    aperture.OffsetX.value = frame->crop_left;
    aperture.OffsetY.value = frame->crop_top;
    aperture.Area.cx = frame->width - frame->crop_left - frame->crop_right;
    aperture.Area.cy = frame->height - frame->crop_top - frame->crop_bottom;
    range = frame->format == AV_PIX_FMT_YUVJ420P || frame->color_range == AVCOL_RANGE_JPEG
            ? MFNominalRange_Normal : MFNominalRange_Wide;

    get_frame_size(decoder->stream_type, &width, &height);
    if (FAILED(IMFMediaType_GetBlob(decoder->stream_type, &MF_MT_MINIMUM_DISPLAY_APERTURE, (BYTE *)&previous,
            sizeof(previous), &size)))
    {
        memset(&previous, 0, sizeof(previous));
        previous.Area.cx = width;
        previous.Area.cy = height;
    }
    if (FAILED(IMFMediaType_GetUINT32(decoder->stream_type, &MF_MT_VIDEO_NOMINAL_RANGE, &previous_range)))
        previous_range = MFNominalRange_Wide;
    if (width == frame->width && height == frame->height && range == previous_range
            && !memcmp(&aperture, &previous, sizeof(aperture)))
    {
        decoder->stream_known = TRUE;
        return S_OK;
    }

    if (FAILED(hr = MFCreateMediaType(&type))) return hr;
    if (FAILED(hr = IMFMediaType_SetUINT64(type, &MF_MT_FRAME_SIZE, (UINT64)frame->width << 32 | frame->height))
            || FAILED(hr = IMFMediaType_SetUINT32(type, &MF_MT_VIDEO_NOMINAL_RANGE, range))
            || FAILED(hr = IMFMediaType_SetBlob(type, &MF_MT_MINIMUM_DISPLAY_APERTURE, (BYTE *)&aperture, sizeof(aperture)))
            || FAILED(hr = IMFMediaType_SetBlob(type, &MF_MT_GEOMETRIC_APERTURE, (BYTE *)&aperture, sizeof(aperture)))
            || FAILED(hr = IMFMediaType_SetBlob(type, &MF_MT_PAN_SCAN_APERTURE, (BYTE *)&aperture, sizeof(aperture))))
        goto done;
    if (frame->sample_aspect_ratio.num > 0 && frame->sample_aspect_ratio.den > 0
            && FAILED(hr = IMFMediaType_SetUINT64(type, &MF_MT_PIXEL_ASPECT_RATIO,
                    (UINT64)frame->sample_aspect_ratio.num << 32 | frame->sample_aspect_ratio.den)))
        goto done;
    if (SUCCEEDED(IMFMediaType_GetUINT64(decoder->output_type, &MF_MT_FRAME_RATE, &ratio))
            && FAILED(hr = IMFMediaType_SetUINT64(type, &MF_MT_FRAME_RATE, ratio)))
        goto done;
    if (FAILED(hr = update_output_info_size(decoder, frame->width, frame->height))) goto done;

    TRACE("PWH264 stream change %ux%u -> %dx%d, shown %ldx%ld\n", width, height, frame->width, frame->height,
            aperture.Area.cx, aperture.Area.cy);
    set_type(&decoder->stream_type, type);
    uninit_allocator(decoder);
    decoder->stream_known = TRUE;
    hr = MF_E_TRANSFORM_STREAM_CHANGE;

done:
    IMFMediaType_Release(type);
    return hr;
}

static HRESULT receive_frame(struct h264_decoder *decoder)
{
    unsigned int errors;
    int ret;

    if (decoder->have_frame) return S_OK;
    if (!decoder->decoder) return MF_E_TRANSFORM_NEED_MORE_INPUT;

    ret = pw_h264_receive(decoder->decoder, decoder->frame);
    if ((errors = pw_h264_errors(decoder->decoder)) != decoder->errors)
    {
        if (!decoder->errors) ERR("PWH264 damaged or unsupported H.264 data; those pictures are skipped\n");
        else WARN("PWH264 %u damaged packets\n", errors);
        decoder->errors = errors;
    }
    if (ret == AVERROR(EAGAIN)) return MF_E_TRANSFORM_NEED_MORE_INPUT;
    if (ret < 0) return ret == AVERROR(ENOMEM) ? E_OUTOFMEMORY : E_FAIL;

    if (!pw_h264_format_supported(decoder->frame))
    {
        ERR("PWH264 %s frames are not supported (8-bit 4:2:0 only, as Windows' decoder)\n",
                av_get_pix_fmt_name(decoder->frame->format));
        av_frame_unref(decoder->frame);
        return MF_E_UNSUPPORTED_FORMAT;
    }
    decoder->have_frame = TRUE;
    return S_OK;
}

static HRESULT copy_frame(struct h264_decoder *decoder, IMFMediaBuffer *buffer, enum pw_h264_format format, UINT32 image_size)
{
    const AVFrame *frame = decoder->frame;
    DWORD capacity, size = 0;
    IMF2DBuffer2 *buffer_2d;
    BYTE *data, *start;
    LONG pitch;
    HRESULT hr;

    /* A 2D buffer (or a surface) has a pitch of its own; Lock() would copy the picture twice. */
    if (SUCCEEDED(IMFMediaBuffer_QueryInterface(buffer, &IID_IMF2DBuffer2, (void **)&buffer_2d)))
    {
        if (SUCCEEDED(hr = IMF2DBuffer2_Lock2DSize(buffer_2d, MF2DBuffer_LockFlags_Write, &data, &pitch, &start, &capacity)))
        {
            size = pitch > 0 ? pw_h264_image_size(format, pitch, frame->height) : 0;
            if (!size || size > capacity || data != start
                    || pitch < (format == PW_H264_YUY2 ? frame->width * 2 : frame->width))
                hr = MF_E_BUFFERTOOSMALL;
            else
                pw_h264_copy(frame, format, data, pitch);
            IMF2DBuffer2_Unlock2D(buffer_2d);
        }
        /* with the padding of the buffer's own pitch, as Windows */
        if (SUCCEEDED(hr)) hr = IMFMediaBuffer_SetCurrentLength(buffer, size);
        IMF2DBuffer2_Release(buffer_2d);
        return hr;
    }

    if (FAILED(hr = IMFMediaBuffer_Lock(buffer, &data, &capacity, NULL))) return hr;
    if (capacity < image_size) hr = MF_E_BUFFERTOOSMALL;
    else pw_h264_copy(frame, format, data, format == PW_H264_YUY2 ? frame->width * 2 : frame->width);
    IMFMediaBuffer_Unlock(buffer);
    return SUCCEEDED(hr) ? IMFMediaBuffer_SetCurrentLength(buffer, image_size) : hr;
}

static HRESULT allocate_sample(struct h264_decoder *decoder, const GUID *subtype, IMFSample **sample)
{
    IMFMediaType *type;
    HRESULT hr;

    if (!decoder->allocator_initialized)
    {
        if (FAILED(hr = create_output_media_type(decoder, subtype, NULL, &type))) return hr;
        hr = IMFVideoSampleAllocatorEx_InitializeSampleAllocatorEx(decoder->allocator, 10, 10, decoder->attributes, type);
        IMFMediaType_Release(type);
        if (FAILED(hr))
        {
            ERR("PWH264 cannot allocate surfaces of the program's device, hr %#lx\n", hr);
            return hr;
        }
        decoder->allocator_initialized = TRUE;
    }
    return IMFVideoSampleAllocatorEx_AllocateSample(decoder->allocator, sample);
}

static void set_sample_times(struct h264_decoder *decoder, IMFSample *sample)
{
    LONGLONG time = decoder->frame->pts, duration = decoder->frame->duration;
    UINT64 rate;

    if (duration <= 0)
    {
        if (FAILED(IMFMediaType_GetUINT64(decoder->input_type, &MF_MT_FRAME_RATE, &rate)) || !(rate >> 32) || !(UINT32)rate)
            rate = (UINT64)30000 << 32 | 1001;
        duration = MulDiv(10000000, (UINT32)rate, rate >> 32);
    }
    /* a frame whose sample had no time follows the one before it */
    if (time == AV_NOPTS_VALUE) time = decoder->next_time == AV_NOPTS_VALUE ? 0 : decoder->next_time;
    decoder->next_time = time + duration;

    IMFSample_SetSampleTime(sample, time);
    IMFSample_SetSampleDuration(sample, duration);
    IMFSample_SetUINT32(sample, &MFSampleExtension_CleanPoint, 1);
    if (decoder->frame->flags & AV_FRAME_FLAG_INTERLACED)
    {
        IMFSample_SetUINT32(sample, &MFSampleExtension_Interlaced, 1);
        IMFSample_SetUINT32(sample, &MFSampleExtension_BottomFieldFirst,
                !(decoder->frame->flags & AV_FRAME_FLAG_TOP_FIELD_FIRST));
    }
}

static HRESULT process_output(struct h264_decoder *decoder, MFT_OUTPUT_DATA_BUFFER *output, DWORD *status)
{
    BOOL provides_samples = !!(decoder->output_info.dwFlags & MFT_OUTPUT_STREAM_PROVIDES_SAMPLES);
    IMFMediaBuffer *buffer;
    IMFSample *sample;
    UINT32 image_size;
    GUID subtype;
    HRESULT hr;

    if (!decoder->output_type) return MF_E_TRANSFORM_TYPE_NOT_SET;
    *status = output->dwStatus = 0;
    if (!output->pSample && !provides_samples) return E_INVALIDARG;
    if (FAILED(hr = IMFMediaType_GetGUID(decoder->output_type, &MF_MT_SUBTYPE, &subtype))) return hr;

    if (decoder->subtype_changed)
    {
        decoder->subtype_changed = FALSE;
        hr = MF_E_TRANSFORM_STREAM_CHANGE;
    }
    else if (SUCCEEDED(hr = receive_frame(decoder))) hr = check_stream_change(decoder);
    if (hr == MF_E_TRANSFORM_STREAM_CHANGE)
        *status = output->dwStatus = MFT_OUTPUT_DATA_BUFFER_FORMAT_CHANGE;
    if (FAILED(hr)) return hr;

    if (FAILED(hr = MFCalculateImageSize(&subtype, decoder->frame->width, decoder->frame->height, &image_size))) return hr;
    if (provides_samples)
    {
        if (FAILED(hr = allocate_sample(decoder, &subtype, &sample))) return hr;
    }
    else IMFSample_AddRef((sample = output->pSample));

    if (SUCCEEDED(hr = IMFSample_ConvertToContiguousBuffer(sample, &buffer)))
    {
        hr = copy_frame(decoder, buffer, output_types[find_output_type(&subtype)].format, image_size);
        IMFMediaBuffer_Release(buffer);
    }
    if (SUCCEEDED(hr))
    {
        set_sample_times(decoder, sample);
        drop_frame(decoder);
        if (provides_samples) IMFSample_AddRef((output->pSample = sample));
    }
    else WARN("PWH264 cannot write a %dx%d frame of %u bytes, hr %#lx\n", decoder->frame->width, decoder->frame->height,
            image_size, hr);
    IMFSample_Release(sample);
    return hr;
}

static HRESULT WINAPI transform_ProcessOutput(IMFTransform *iface, DWORD flags, DWORD count,
        MFT_OUTPUT_DATA_BUFFER *samples, DWORD *status)
{
    struct h264_decoder *decoder = impl_from_IMFTransform(iface);
    HRESULT hr;

    TRACE("iface %p, flags %#lx, count %lu, samples %p, status %p.\n", iface, flags, count, samples, status);

    if (count != 1) return E_INVALIDARG;
    EnterCriticalSection(&decoder->cs);
    hr = process_output(decoder, samples, status);
    LeaveCriticalSection(&decoder->cs);
    return hr;
}

static const IMFTransformVtbl transform_vtbl =
{
    transform_QueryInterface,
    transform_AddRef,
    transform_Release,
    transform_GetStreamLimits,
    transform_GetStreamCount,
    transform_GetStreamIDs,
    transform_GetInputStreamInfo,
    transform_GetOutputStreamInfo,
    transform_GetAttributes,
    transform_GetInputStreamAttributes,
    transform_GetOutputStreamAttributes,
    transform_DeleteInputStream,
    transform_AddInputStreams,
    transform_GetInputAvailableType,
    transform_GetOutputAvailableType,
    transform_SetInputType,
    transform_SetOutputType,
    transform_GetInputCurrentType,
    transform_GetOutputCurrentType,
    transform_GetInputStatus,
    transform_GetOutputStatus,
    transform_SetOutputBounds,
    transform_ProcessEvent,
    transform_ProcessMessage,
    transform_ProcessInput,
    transform_ProcessOutput,
};

static HRESULT WINAPI factory_CreateInstance(IClassFactory *iface, IUnknown *outer, REFIID riid, void **out)
{
    struct h264_decoder *decoder;
    HRESULT hr;

    TRACE("outer %p, riid %s, out %p.\n", outer, debugstr_guid(riid), out);

    *out = NULL;
    if (outer) return CLASS_E_NOAGGREGATION;
    if (!(decoder = calloc(1, sizeof(*decoder)))) return E_OUTOFMEMORY;
    decoder->IMFTransform_iface.lpVtbl = &transform_vtbl;
    decoder->refcount = 1;
    decoder->next_time = AV_NOPTS_VALUE;
    decoder->output_info.dwFlags = MFT_OUTPUT_STREAM_WHOLE_SAMPLES | MFT_OUTPUT_STREAM_SINGLE_SAMPLE_PER_BUFFER
            | MFT_OUTPUT_STREAM_FIXED_SAMPLE_SIZE;
    decoder->output_info.cbSize = 1920 * 1088 * 2;
    InitializeCriticalSection(&decoder->cs);

    if (!(decoder->frame = av_frame_alloc())) hr = E_OUTOFMEMORY;
    else if (SUCCEEDED(hr = MFCreateMediaType(&decoder->stream_type))
            && SUCCEEDED(hr = MFCreateAttributes(&decoder->attributes, 16))
            && SUCCEEDED(hr = IMFAttributes_SetUINT32(decoder->attributes, &MF_LOW_LATENCY, FALSE))
            && SUCCEEDED(hr = IMFAttributes_SetUINT32(decoder->attributes, &MF_SA_D3D_AWARE, TRUE))
            && SUCCEEDED(hr = IMFAttributes_SetUINT32(decoder->attributes, &MF_SA_D3D11_AWARE, TRUE))
            && SUCCEEDED(hr = IMFAttributes_SetUINT32(decoder->attributes,
                    &MFT_DECODER_EXPOSE_OUTPUT_TYPES_IN_NATIVE_ORDER, FALSE))
            && SUCCEEDED(hr = IMFAttributes_SetUINT32(decoder->attributes, &CODECAPI_AVDecVideoAcceleration_H264, TRUE))
            && SUCCEEDED(hr = MFCreateAttributes(&decoder->output_attributes, 0))
            && SUCCEEDED(hr = MFCreateVideoSampleAllocatorEx(&IID_IMFVideoSampleAllocatorEx, (void **)&decoder->allocator)))
        hr = IMFTransform_QueryInterface(&decoder->IMFTransform_iface, riid, out);

    IMFTransform_Release(&decoder->IMFTransform_iface);
    return hr;
}

static HRESULT WINAPI factory_QueryInterface(IClassFactory *iface, REFIID riid, void **out)
{
    *out = IsEqualGUID(riid, &IID_IClassFactory) || IsEqualGUID(riid, &IID_IUnknown) ? iface : NULL;
    return *out ? S_OK : E_NOINTERFACE;
}

static ULONG WINAPI factory_AddRef(IClassFactory *iface)
{
    return 2;
}

static ULONG WINAPI factory_Release(IClassFactory *iface)
{
    return 1;
}

static HRESULT WINAPI factory_LockServer(IClassFactory *iface, BOOL lock)
{
    return S_OK;
}

static const IClassFactoryVtbl factory_vtbl =
{
    factory_QueryInterface,
    factory_AddRef,
    factory_Release,
    factory_CreateInstance,
    factory_LockServer,
};

/* used by Wine's dlls/msmpeg2vdec/msmpeg2vdec.c */
IClassFactory h264_decoder_factory = {&factory_vtbl};
