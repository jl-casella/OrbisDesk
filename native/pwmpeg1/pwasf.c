/* SPDX-License-Identifier: LGPL-2.1-or-later */
/*
 * OrbisDesk WM ASF source reader.
 *
 * Wine's DirectShow WM ASF Reader depends on IWMReader from winegstreamer.
 * OrbisDesk has no GStreamer, but its Media Foundation SourceReader is backed
 * by the FFmpeg winedmo demuxer and WMV MFT.  This source filter exposes that
 * existing path to DirectShow programs which call IGraphBuilder::RenderFile.
 */
#define COBJMACROS
#include "dshow.h"
#include "mfapi.h"
#include "mferror.h"
#include "mfidl.h"
#include "mfreadwrite.h"
#include "wine/strmbase.h"
#include "wine/debug.h"

WINE_DEFAULT_DEBUG_CHANNEL(quartz);

struct pw_asf_filter;

struct pw_asf_pin
{
    struct strmbase_source source;
    struct pw_asf_filter *filter;
    BOOL video;
    DWORD stream_index;
    IMFSourceReader *reader;
    AM_MEDIA_TYPE media_type;
    HANDLE thread;
    SourceSeeking seek;
};

struct pw_asf_filter
{
    struct strmbase_filter filter;
    IFileSourceFilter file_source;
    struct pw_asf_pin video, audio;
    WCHAR *file_name;
    struct pw_asf_pin *pin_order[2];
    unsigned int pin_count;
    BOOL mf_started;
    volatile LONG stopping;
};

const GUID CLSID_PWAsfReader = {0x187463a0, 0x5bb7, 0x11d3, {0xac,0xbe,0x00,0x80,0xc7,0x5e,0x24,0x6e}};

static inline struct pw_asf_filter *impl_from_filter(struct strmbase_filter *iface)
{
    return CONTAINING_RECORD(iface, struct pw_asf_filter, filter);
}

static inline struct pw_asf_pin *impl_from_pin(struct strmbase_source *iface)
{
    return CONTAINING_RECORD(iface, struct pw_asf_pin, source);
}

static HRESULT make_video_type(IMFMediaType *mf, AM_MEDIA_TYPE *out)
{
    VIDEOINFOHEADER *format;
    GUID subtype;
    UINT64 packed;
    UINT32 width, height, numerator = 0, denominator = 1;
    DWORD fourcc, bits;
    HRESULT hr;

    if (FAILED(hr = IMFMediaType_GetUINT64(mf, &MF_MT_FRAME_SIZE, &packed)))
        return FAILED(hr) ? hr : MF_E_INVALIDMEDIATYPE;
    width = packed >> 32;
    height = packed;
    if (!width || !height) return MF_E_INVALIDMEDIATYPE;
    IMFMediaType_GetGUID(mf, &MF_MT_SUBTYPE, &subtype);
    if (SUCCEEDED(IMFMediaType_GetUINT64(mf, &MF_MT_FRAME_RATE, &packed)))
    {
        numerator = packed >> 32;
        denominator = packed;
    }

    if (IsEqualGUID(&subtype, &MFVideoFormat_IYUV)) { fourcc = mmioFOURCC('I','Y','U','V'); bits = 12; subtype = MEDIASUBTYPE_IYUV; }
    else if (IsEqualGUID(&subtype, &MFVideoFormat_I420)) { fourcc = mmioFOURCC('I','4','2','0'); bits = 12; subtype = MEDIASUBTYPE_IYUV; }
    else if (IsEqualGUID(&subtype, &MFVideoFormat_RGB32)) { fourcc = BI_RGB; bits = 32; subtype = MEDIASUBTYPE_RGB32; }
    else return MF_E_INVALIDMEDIATYPE;

    if (!(format = CoTaskMemAlloc(sizeof(*format)))) return E_OUTOFMEMORY;
    memset(format, 0, sizeof(*format));
    SetRect(&format->rcSource, 0, 0, width, height);
    format->rcTarget = format->rcSource;
    format->AvgTimePerFrame = numerator ? (REFERENCE_TIME)(10000000ull * denominator / numerator) : 333333;
    format->bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    format->bmiHeader.biWidth = width;
    format->bmiHeader.biHeight = height;
    format->bmiHeader.biPlanes = 1;
    format->bmiHeader.biBitCount = bits;
    format->bmiHeader.biCompression = fourcc;
    format->bmiHeader.biSizeImage = bits == 12 ? width * height * 3 / 2 : width * height * 4;

    memset(out, 0, sizeof(*out));
    out->majortype = MEDIATYPE_Video;
    out->subtype = subtype;
    out->bFixedSizeSamples = TRUE;
    out->bTemporalCompression = FALSE;
    out->lSampleSize = format->bmiHeader.biSizeImage;
    out->formattype = FORMAT_VideoInfo;
    out->cbFormat = sizeof(*format);
    out->pbFormat = (BYTE *)format;
    return S_OK;
}

static HRESULT make_audio_type(IMFMediaType *mf, AM_MEDIA_TYPE *out)
{
    WAVEFORMATEX *format;
    UINT32 channels, rate, bits;
    HRESULT hr;

    if (FAILED(hr = IMFMediaType_GetUINT32(mf, &MF_MT_AUDIO_NUM_CHANNELS, &channels)) ||
        FAILED(hr = IMFMediaType_GetUINT32(mf, &MF_MT_AUDIO_SAMPLES_PER_SECOND, &rate))) return hr;
    if (FAILED(IMFMediaType_GetUINT32(mf, &MF_MT_AUDIO_BITS_PER_SAMPLE, &bits))) bits = 16;
    if (!channels || !rate || !bits || bits % 8) return MF_E_INVALIDMEDIATYPE;
    if (!(format = CoTaskMemAlloc(sizeof(*format)))) return E_OUTOFMEMORY;
    memset(format, 0, sizeof(*format));
    format->wFormatTag = WAVE_FORMAT_PCM;
    format->nChannels = channels;
    format->nSamplesPerSec = rate;
    format->wBitsPerSample = bits;
    format->nBlockAlign = channels * bits / 8;
    format->nAvgBytesPerSec = rate * format->nBlockAlign;
    memset(out, 0, sizeof(*out));
    out->majortype = MEDIATYPE_Audio;
    out->subtype = MEDIASUBTYPE_PCM;
    out->bFixedSizeSamples = TRUE;
    out->lSampleSize = format->nBlockAlign;
    out->formattype = FORMAT_WaveFormatEx;
    out->cbFormat = sizeof(*format);
    out->pbFormat = (BYTE *)format;
    return S_OK;
}

static HRESULT open_pin(struct pw_asf_pin *pin, const WCHAR *path)
{
    IMFMediaType *type = NULL;
    GUID output_subtype;
    PROPVARIANT duration;
    HRESULT hr;

    pin->stream_index = pin->video ? MF_SOURCE_READER_FIRST_VIDEO_STREAM : MF_SOURCE_READER_FIRST_AUDIO_STREAM;
    if (FAILED(hr = MFCreateSourceReaderFromURL(path, NULL, &pin->reader))) goto failed;
    IMFSourceReader_SetStreamSelection(pin->reader, MF_SOURCE_READER_ALL_STREAMS, FALSE);
    if (FAILED(hr = IMFSourceReader_SetStreamSelection(pin->reader, pin->stream_index, TRUE))) goto failed;

    if (FAILED(hr = MFCreateMediaType(&type))) goto failed;
    IMFMediaType_SetGUID(type, &MF_MT_MAJOR_TYPE, pin->video ? &MFMediaType_Video : &MFMediaType_Audio);
    output_subtype = pin->video ? MFVideoFormat_IYUV : MFAudioFormat_PCM;
    IMFMediaType_SetGUID(type, &MF_MT_SUBTYPE, &output_subtype);
    hr = IMFSourceReader_SetCurrentMediaType(pin->reader, pin->stream_index, NULL, type);
    IMFMediaType_Release(type);
    type = NULL;
    if (FAILED(hr)) goto failed;
    if (FAILED(hr = IMFSourceReader_GetCurrentMediaType(pin->reader, pin->stream_index, &type))) goto failed;
    hr = pin->video ? make_video_type(type, &pin->media_type) : make_audio_type(type, &pin->media_type);
    IMFMediaType_Release(type);
    if (FAILED(hr)) goto failed;
    PropVariantInit(&duration);
    if (SUCCEEDED(IMFSourceReader_GetPresentationAttribute(pin->reader,
            MF_SOURCE_READER_MEDIASOURCE, &MF_PD_DURATION, &duration)) &&
            duration.vt == VT_UI8 && duration.uhVal.QuadPart <= MAXLONGLONG)
        pin->seek.llDuration = pin->seek.llStop = duration.uhVal.QuadPart;
    PropVariantClear(&duration);
    TRACE("PWASF %s duration %lld (100 ns units)\n", pin->video ? "video" : "audio", (long long)pin->seek.llDuration);
    return S_OK;

failed:
    if (type) IMFMediaType_Release(type);
    if (pin->reader) IMFSourceReader_Release(pin->reader);
    pin->reader = NULL;
    return hr;
}

static inline struct pw_asf_pin *impl_from_IMediaSeeking(IMediaSeeking *iface)
{
    return CONTAINING_RECORD(iface, struct pw_asf_pin, seek.IMediaSeeking_iface);
}

static HRESULT WINAPI seeking_QueryInterface(IMediaSeeking *iface, REFIID iid, void **out)
{
    return IPin_QueryInterface(&impl_from_IMediaSeeking(iface)->source.pin.IPin_iface, iid, out);
}

static ULONG WINAPI seeking_AddRef(IMediaSeeking *iface)
{
    return IPin_AddRef(&impl_from_IMediaSeeking(iface)->source.pin.IPin_iface);
}

static ULONG WINAPI seeking_Release(IMediaSeeking *iface)
{
    return IPin_Release(&impl_from_IMediaSeeking(iface)->source.pin.IPin_iface);
}

/* Expose duration and stop position like the AVI splitter. Workers start at the beginning. */
static HRESULT WINAPI seeking_change(IMediaSeeking *iface)
{
    return S_OK;
}

static const IMediaSeekingVtbl seeking_vtbl =
{
    seeking_QueryInterface,
    seeking_AddRef,
    seeking_Release,
    SourceSeekingImpl_GetCapabilities,
    SourceSeekingImpl_CheckCapabilities,
    SourceSeekingImpl_IsFormatSupported,
    SourceSeekingImpl_QueryPreferredFormat,
    SourceSeekingImpl_GetTimeFormat,
    SourceSeekingImpl_IsUsingTimeFormat,
    SourceSeekingImpl_SetTimeFormat,
    SourceSeekingImpl_GetDuration,
    SourceSeekingImpl_GetStopPosition,
    SourceSeekingImpl_GetCurrentPosition,
    SourceSeekingImpl_ConvertTimeFormat,
    SourceSeekingImpl_SetPositions,
    SourceSeekingImpl_GetPositions,
    SourceSeekingImpl_GetAvailable,
    SourceSeekingImpl_SetRate,
    SourceSeekingImpl_GetRate,
    SourceSeekingImpl_GetPreroll,
};

static HRESULT source_query_interface(struct strmbase_pin *iface, REFIID iid, void **out)
{
    struct pw_asf_pin *stream = impl_from_pin(CONTAINING_RECORD(iface, struct strmbase_source, pin));

    if (!stream->seek.llDuration || !IsEqualGUID(iid, &IID_IMediaSeeking)) return E_NOINTERFACE;
    *out = &stream->seek.IMediaSeeking_iface;
    IMediaSeeking_AddRef(&stream->seek.IMediaSeeking_iface);
    return S_OK;
}

static HRESULT source_query_accept(struct strmbase_pin *iface, const AM_MEDIA_TYPE *mt)
{
    struct pw_asf_pin *pin = impl_from_pin(CONTAINING_RECORD(iface, struct strmbase_source, pin));
    return IsEqualGUID(&mt->majortype, &pin->media_type.majortype) &&
           IsEqualGUID(&mt->subtype, &pin->media_type.subtype) ? S_OK : S_FALSE;
}

static HRESULT source_get_media_type(struct strmbase_pin *iface, unsigned int index, AM_MEDIA_TYPE *mt)
{
    struct pw_asf_pin *pin = impl_from_pin(CONTAINING_RECORD(iface, struct strmbase_source, pin));
    if (index || !pin->reader) return VFW_S_NO_MORE_ITEMS;
    return CopyMediaType(mt, &pin->media_type);
}

static HRESULT WINAPI decide_buffer_size(struct strmbase_source *iface, IMemAllocator *allocator,
        ALLOCATOR_PROPERTIES *props)
{
    struct pw_asf_pin *pin = impl_from_pin(iface);
    ALLOCATOR_PROPERTIES actual;
    LONG size = pin->media_type.lSampleSize;
    if (IsEqualGUID(&pin->media_type.majortype, &MEDIATYPE_Audio))
        size = ((WAVEFORMATEX *)pin->media_type.pbFormat)->nAvgBytesPerSec / 10;
    props->cBuffers = max(props->cBuffers, pin->video ? 3 : 8);
    props->cbBuffer = max(props->cbBuffer, max(size, 4096));
    props->cbAlign = max(props->cbAlign, 1);
    return IMemAllocator_SetProperties(allocator, props, &actual);
}

static const struct strmbase_source_ops source_ops = {
    .base.pin_query_interface = source_query_interface,
    .base.pin_query_accept = source_query_accept,
    .base.pin_get_media_type = source_get_media_type,
    .pfnAttemptConnection = BaseOutputPinImpl_AttemptConnection,
    .pfnDecideAllocator = BaseOutputPinImpl_DecideAllocator,
    .pfnDecideBufferSize = decide_buffer_size,
};

static DWORD WINAPI read_thread(void *arg)
{
    struct pw_asf_pin *pin = arg;
    struct pw_asf_filter *filter = pin->filter;
    HRESULT hr = S_OK;
    unsigned int delivered = 0;
    IPin_NewSegment(pin->source.pin.peer, 0, pin->seek.llStop ? pin->seek.llStop : MAXLONGLONG, 1.0);

    while (!filter->stopping)
    {
        DWORD actual_stream = pin->stream_index, flags = 0;
        LONGLONG time = 0, duration = 0;
        IMFSample *mf_sample = NULL;
        IMFMediaBuffer *mf_buffer = NULL;
        BYTE *src, *dst;
        DWORD length = 0;
        IMediaSample *sample;
        REFERENCE_TIME start, stop;

        hr = IMFSourceReader_ReadSample(pin->reader, pin->stream_index, 0, &actual_stream, &flags, &time, &mf_sample);
        if (FAILED(hr) || (flags & MF_SOURCE_READERF_ENDOFSTREAM)) break;
        if (!mf_sample) continue;
        if (FAILED(hr = IMFSample_ConvertToContiguousBuffer(mf_sample, &mf_buffer))) { IMFSample_Release(mf_sample); break; }
        if (FAILED(hr = IMFMediaBuffer_Lock(mf_buffer, &src, NULL, &length)))
        {
            IMFMediaBuffer_Release(mf_buffer); IMFSample_Release(mf_sample); break;
        }
        if (FAILED(hr = IMemAllocator_GetBuffer(pin->source.pAllocator, &sample, NULL, NULL, 0)))
        {
            IMFMediaBuffer_Unlock(mf_buffer); IMFMediaBuffer_Release(mf_buffer); IMFSample_Release(mf_sample); break;
        }
        if (length > IMediaSample_GetSize(sample))
        {
            ERR("PWASF %s sample %lu exceeds allocator buffer %ld\n", pin->video ? "video" : "audio", length,
                IMediaSample_GetSize(sample));
            hr = E_FAIL;
        }
        else
        {
            IMediaSample_GetPointer(sample, &dst);
            memcpy(dst, src, length);
            IMediaSample_SetActualDataLength(sample, length);
            start = time;
            if (FAILED(IMFSample_GetSampleDuration(mf_sample, &duration)))
                duration = pin->video ? ((VIDEOINFOHEADER *)pin->media_type.pbFormat)->AvgTimePerFrame :
                    (REFERENCE_TIME)((LONGLONG)length * 10000000 / ((WAVEFORMATEX *)pin->media_type.pbFormat)->nAvgBytesPerSec);
            stop = start + duration;
            IMediaSample_SetTime(sample, &start, &stop);
            IMediaSample_SetSyncPoint(sample, TRUE);
            IMediaSample_SetDiscontinuity(sample, !delivered);
            hr = IMemInputPin_Receive(pin->source.pMemInputPin, sample);
        }
        IMediaSample_Release(sample);
        IMFMediaBuffer_Unlock(mf_buffer);
        IMFMediaBuffer_Release(mf_buffer);
        IMFSample_Release(mf_sample);
        if (hr != S_OK) break;
        delivered++;
    }
    if (!filter->stopping && hr == S_OK) IPin_EndOfStream(pin->source.pin.peer);
    ERR("PWASF %s stream ended samples=%u hr=%#lx\n", pin->video ? "video" : "audio", delivered, hr);
    return 0;
}

static struct strmbase_pin *get_pin(struct strmbase_filter *iface, unsigned int index)
{
    struct pw_asf_filter *filter = impl_from_filter(iface);
    if (index >= filter->pin_count) return NULL;
    return &filter->pin_order[index]->source.pin;
}

static HRESULT query_interface(struct strmbase_filter *iface, REFIID iid, void **out)
{
    struct pw_asf_filter *filter = impl_from_filter(iface);
    if (!IsEqualGUID(iid, &IID_IFileSourceFilter)) return E_NOINTERFACE;
    *out = &filter->file_source;
    IUnknown_AddRef((IUnknown *)*out);
    return S_OK;
}

static HRESULT init_stream(struct strmbase_filter *iface)
{
    struct pw_asf_filter *filter = impl_from_filter(iface);
    struct pw_asf_pin *pins[] = {&filter->video, &filter->audio};
    unsigned int i;
    filter->stopping = 0;
    for (i = 0; i < ARRAY_SIZE(pins); ++i)
    {
        struct pw_asf_pin *pin = pins[i];
        if (!pin->reader || !pin->source.pin.peer) continue;
        if (FAILED(IMemAllocator_Commit(pin->source.pAllocator))) return E_FAIL;
        if (!(pin->thread = CreateThread(NULL, 0, read_thread, pin, 0, NULL))) return HRESULT_FROM_WIN32(GetLastError());
    }
    return S_OK;
}

static HRESULT cleanup_stream(struct strmbase_filter *iface)
{
    struct pw_asf_filter *filter = impl_from_filter(iface);
    struct pw_asf_pin *pins[] = {&filter->video, &filter->audio};
    unsigned int i;
    InterlockedExchange(&filter->stopping, 1);
    for (i = 0; i < ARRAY_SIZE(pins); ++i)
    {
        struct pw_asf_pin *pin = pins[i];
        if (!pin->thread) continue;
        IMFSourceReader_Flush(pin->reader, pin->stream_index);
        WaitForSingleObject(pin->thread, INFINITE);
        CloseHandle(pin->thread);
        pin->thread = NULL;
        IMemAllocator_Decommit(pin->source.pAllocator);
    }
    return S_OK;
}

static void destroy_filter(struct strmbase_filter *iface)
{
    struct pw_asf_filter *filter = impl_from_filter(iface);
    struct pw_asf_pin *pins[] = {&filter->video, &filter->audio};
    unsigned int i;
    for (i = 0; i < ARRAY_SIZE(pins); ++i)
    {
        struct pw_asf_pin *pin = pins[i];
        if (pin->source.pin.peer) { IPin_Disconnect(pin->source.pin.peer); IPin_Disconnect(&pin->source.pin.IPin_iface); }
        if (pin->reader) IMFSourceReader_Release(pin->reader);
        FreeMediaType(&pin->media_type);
        strmbase_seeking_cleanup(&pin->seek);
        strmbase_source_cleanup(&pin->source);
    }
    free(filter->file_name);
    if (filter->mf_started) MFShutdown();
    strmbase_filter_cleanup(&filter->filter);
    free(filter);
}

static const struct strmbase_filter_ops filter_ops = {
    .filter_get_pin = get_pin,
    .filter_destroy = destroy_filter,
    .filter_query_interface = query_interface,
    .filter_init_stream = init_stream,
    .filter_cleanup_stream = cleanup_stream,
};

static inline struct pw_asf_filter *impl_from_file_source(IFileSourceFilter *iface)
{
    return CONTAINING_RECORD(iface, struct pw_asf_filter, file_source);
}
static HRESULT WINAPI file_query(IFileSourceFilter *iface, REFIID iid, void **out)
{ return IBaseFilter_QueryInterface(&impl_from_file_source(iface)->filter.IBaseFilter_iface, iid, out); }
static ULONG WINAPI file_addref(IFileSourceFilter *iface)
{ return IBaseFilter_AddRef(&impl_from_file_source(iface)->filter.IBaseFilter_iface); }
static ULONG WINAPI file_release(IFileSourceFilter *iface)
{ return IBaseFilter_Release(&impl_from_file_source(iface)->filter.IBaseFilter_iface); }
static HRESULT WINAPI file_load(IFileSourceFilter *iface, LPCOLESTR path, const AM_MEDIA_TYPE *mt)
{
    struct pw_asf_filter *filter = impl_from_file_source(iface);
    HRESULT video_hr, audio_hr;
    if (!path) return E_POINTER;
    if (filter->file_name) return E_FAIL;
    filter->file_name = wcsdup(path);
    if (!filter->file_name) return E_OUTOFMEMORY;
    if (FAILED(video_hr = MFStartup(MF_VERSION, MFSTARTUP_FULL))) return video_hr;
    filter->mf_started = TRUE;
    video_hr = open_pin(&filter->video, path);
    audio_hr = open_pin(&filter->audio, path);
    filter->pin_count = 0;
    if (SUCCEEDED(video_hr)) filter->pin_order[filter->pin_count++] = &filter->video;
    if (SUCCEEDED(audio_hr)) filter->pin_order[filter->pin_count++] = &filter->audio;
    if (!filter->pin_count) return video_hr;
    BaseFilterImpl_IncrementPinVersion(&filter->filter);
    ERR("PWASF opened %s video_hr=%#lx audio_hr=%#lx pins=%u\n", debugstr_w(path), video_hr, audio_hr, filter->pin_count);
    return S_OK;
}
static HRESULT WINAPI file_get_cur(IFileSourceFilter *iface, LPOLESTR *path, AM_MEDIA_TYPE *mt)
{
    struct pw_asf_filter *filter = impl_from_file_source(iface);
    if (!path) return E_POINTER;
    *path = filter->file_name ? CoTaskMemAlloc((wcslen(filter->file_name) + 1) * sizeof(WCHAR)) : NULL;
    if (filter->file_name && !*path) return E_OUTOFMEMORY;
    if (*path) wcscpy(*path, filter->file_name);
    if (mt) { memset(mt, 0, sizeof(*mt)); mt->majortype = GUID_NULL; mt->subtype = GUID_NULL; }
    return S_OK;
}
static const IFileSourceFilterVtbl file_source_vtbl = {file_query, file_addref, file_release, file_load, file_get_cur};

HRESULT pwasf_create(IUnknown *outer, IUnknown **out)
{
    struct pw_asf_filter *filter;
    if (!(filter = calloc(1, sizeof(*filter)))) return E_OUTOFMEMORY;
    strmbase_filter_init(&filter->filter, outer, &CLSID_PWAsfReader, &filter_ops);
    strmbase_source_init(&filter->video.source, &filter->filter, L"Raw Video", &source_ops);
    strmbase_source_init(&filter->audio.source, &filter->filter, L"Raw Audio", &source_ops);
    strmbase_seeking_init(&filter->video.seek, &seeking_vtbl, seeking_change, seeking_change, seeking_change);
    strmbase_seeking_init(&filter->audio.seek, &seeking_vtbl, seeking_change, seeking_change, seeking_change);
    filter->video.filter = filter->audio.filter = filter;
    filter->video.video = TRUE;
    filter->file_source.lpVtbl = &file_source_vtbl;
    *out = &filter->filter.IUnknown_inner;
    return S_OK;
}
