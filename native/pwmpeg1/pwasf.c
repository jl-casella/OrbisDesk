/* SPDX-License-Identifier: LGPL-2.1-or-later */
/*
 * OrbisDesk WM ASF source reader.
 *
 * Wine's DirectShow WM ASF Reader depends on IWMReader from winegstreamer.
 * OrbisDesk has no GStreamer, but its Media Foundation SourceReader is backed
 * by the FFmpeg winedmo demuxer and WMV MFT.  This source filter exposes that
 * existing path to DirectShow programs which call IGraphBuilder::RenderFile.
 *
 * Both pins read from one SourceReader: winedmo decodes every stream of the file it
 * opens, so a reader per pin decoded the video twice.  Each pin delivers on its own
 * thread.  A run, and a seek while paused or running, starts at the pins' position.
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

/* As pwavi.c: the open and stream lines follow the trace switch (PW_TRACE=0|1); unset counts as on.
 * Failures always log. */
static BOOL pwasf_traced(void)
{
    static LONG traced = -1;

    if (traced < 0)
    {
        WCHAR value[4];

        traced = !(GetEnvironmentVariableW(L"PW_TRACE", value, ARRAY_SIZE(value)) == 1 && value[0] == '0');
    }
    return traced;
}

/* How far the audio thread may read ahead of the video thread. The shared source keeps the frames it passes
 * on the way, so without a limit an unpaced audio branch would leave the whole decoded film in memory. */
#define AUDIO_LEAD 10000000

struct pw_asf_filter;

struct pw_asf_pin
{
    struct strmbase_source source;
    struct pw_asf_filter *filter;
    BOOL video;
    DWORD stream_index;
    BOOL available;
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

    IMFSourceReader *reader;
    BOOL reader_used;                   /* it is no longer at the start of the file */
    REFERENCE_TIME start, stop;         /* the segment being delivered; stop is MAXLONGLONG without a limit */
    CRITICAL_SECTION progress_cs;
    CONDITION_VARIABLE progress_cv;
    LONGLONG video_time;                /* of the last frame read; MAXLONGLONG when no video thread reads */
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
        return hr;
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
    /* winedmo rounds the chroma planes of an odd size up */
    format->bmiHeader.biSizeImage = bits == 12 ? width * height + 2 * ((width + 1) / 2) * ((height + 1) / 2)
            : width * height * 4;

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

static HRESULT open_pin(struct pw_asf_pin *pin, LONGLONG duration)
{
    IMFSourceReader *reader = pin->filter->reader;
    IMFMediaType *type;
    HRESULT hr;

    pin->stream_index = pin->video ? MF_SOURCE_READER_FIRST_VIDEO_STREAM : MF_SOURCE_READER_FIRST_AUDIO_STREAM;
    if (FAILED(hr = IMFSourceReader_SetStreamSelection(reader, pin->stream_index, TRUE))) return hr;

    if (FAILED(hr = MFCreateMediaType(&type))) return hr;
    IMFMediaType_SetGUID(type, &MF_MT_MAJOR_TYPE, pin->video ? &MFMediaType_Video : &MFMediaType_Audio);
    IMFMediaType_SetGUID(type, &MF_MT_SUBTYPE, pin->video ? &MFVideoFormat_IYUV : &MFAudioFormat_PCM);
    hr = IMFSourceReader_SetCurrentMediaType(reader, pin->stream_index, NULL, type);
    IMFMediaType_Release(type);
    if (FAILED(hr)) return hr;
    if (FAILED(hr = IMFSourceReader_GetCurrentMediaType(reader, pin->stream_index, &type))) return hr;
    hr = pin->video ? make_video_type(type, &pin->media_type) : make_audio_type(type, &pin->media_type);
    IMFMediaType_Release(type);
    if (FAILED(hr)) return hr;

    pin->seek.llDuration = pin->seek.llStop = duration;
    pin->available = TRUE;
    return S_OK;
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

static HRESULT start_streams(struct pw_asf_filter *filter);
static void stop_streams(struct pw_asf_filter *filter);

/* seeking_SetPositions does the work once both positions are known */
static HRESULT WINAPI seeking_change(IMediaSeeking *iface)
{
    return S_OK;
}

/* Only the normal rate is played. SourceSeekingImpl_SetRate has stored the new one, and holds the lock. */
static HRESULT WINAPI seeking_change_rate(IMediaSeeking *iface)
{
    impl_from_IMediaSeeking(iface)->seek.dRate = 1.0;
    return E_NOTIMPL;
}

static HRESULT WINAPI seeking_SetPositions(IMediaSeeking *iface, LONGLONG *current, DWORD current_flags,
        LONGLONG *stop, DWORD stop_flags)
{
    struct pw_asf_pin *pin = impl_from_IMediaSeeking(iface);
    struct pw_asf_filter *filter = pin->filter;
    struct pw_asf_pin *pins[] = {&filter->video, &filter->audio};
    BOOL moved = (current_flags | stop_flags) & AM_SEEKING_PositioningBitsMask, restart;
    LONGLONG new_current, new_stop;
    HRESULT hr = S_OK;
    unsigned int i;

    EnterCriticalSection(&filter->filter.filter_cs);

    if ((restart = moved && filter->filter.state != State_Stopped))
    {
        BOOL flushed[ARRAY_SIZE(pins)];

        InterlockedExchange(&filter->stopping, 1);
        for (i = 0; i < ARRAY_SIZE(pins); ++i)
        {
            /* lets a thread that waits in a renderer go */
            if ((flushed[i] = !!pins[i]->thread)) IPin_BeginFlush(pins[i]->source.pin.peer);
        }
        stop_streams(filter);
        for (i = 0; i < ARRAY_SIZE(pins); ++i)
            if (flushed[i]) IPin_EndFlush(pins[i]->source.pin.peer);
    }

    SourceSeekingImpl_SetPositions(iface, current, current_flags, stop, stop_flags);
    /* one file, one position: the graph sets both pins, a program may set only one */
    SourceSeekingImpl_GetPositions(iface, &new_current, &new_stop);
    for (i = 0; i < ARRAY_SIZE(pins); ++i)
    {
        EnterCriticalSection(&pins[i]->seek.cs);
        pins[i]->seek.llCurrent = new_current;
        pins[i]->seek.llStop = new_stop;
        LeaveCriticalSection(&pins[i]->seek.cs);
    }

    if (restart) hr = start_streams(filter);

    LeaveCriticalSection(&filter->filter.filter_cs);
    return hr;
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
    seeking_SetPositions,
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
    if (index || !pin->available) return VFW_S_NO_MORE_ITEMS;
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

static REFERENCE_TIME audio_time(const struct pw_asf_pin *pin, LONGLONG bytes)
{
    return bytes * 10000000 / ((WAVEFORMATEX *)pin->media_type.pbFormat)->nAvgBytesPerSec;
}

/* One decoded sample, times relative to the segment. Decoded audio larger than the allocator's buffers goes
 * out in several samples. */
static HRESULT deliver(struct pw_asf_pin *pin, const BYTE *data, DWORD length, REFERENCE_TIME start,
        REFERENCE_TIME stop, BOOL discontinuity)
{
    DWORD offset = 0;
    HRESULT hr;

    do
    {
        REFERENCE_TIME part_start = start, part_stop = stop;
        DWORD size = length - offset, capacity;
        IMediaSample *sample;
        BYTE *dst;

        if (FAILED(hr = IMemAllocator_GetBuffer(pin->source.pAllocator, &sample, NULL, NULL, 0))) return hr;
        capacity = IMediaSample_GetSize(sample);
        if (!pin->video) capacity -= capacity % ((WAVEFORMATEX *)pin->media_type.pbFormat)->nBlockAlign;
        if (size > capacity && (pin->video || !capacity))
        {
            ERR("PWASF %s sample %lu exceeds allocator buffer %ld\n", pin->video ? "video" : "audio", length,
                IMediaSample_GetSize(sample));
            IMediaSample_Release(sample);
            return VFW_E_BUFFER_OVERFLOW;
        }
        if (!pin->video)
        {
            size = min(size, capacity);
            part_start = start + audio_time(pin, offset);
            if (offset + size < length) part_stop = start + audio_time(pin, offset + size);
        }
        IMediaSample_GetPointer(sample, &dst);
        memcpy(dst, data + offset, size);
        IMediaSample_SetActualDataLength(sample, size);
        IMediaSample_SetTime(sample, &part_start, &part_stop);
        IMediaSample_SetSyncPoint(sample, TRUE);
        IMediaSample_SetDiscontinuity(sample, discontinuity && !offset);
        hr = IMemInputPin_Receive(pin->source.pMemInputPin, sample);
        IMediaSample_Release(sample);
        offset += size;
    } while (hr == S_OK && offset < length);
    return hr;
}

static void set_video_time(struct pw_asf_filter *filter, LONGLONG time)
{
    EnterCriticalSection(&filter->progress_cs);
    filter->video_time = time;
    LeaveCriticalSection(&filter->progress_cs);
    WakeAllConditionVariable(&filter->progress_cv);
}

static void wait_for_video(struct pw_asf_filter *filter, LONGLONG time)
{
    EnterCriticalSection(&filter->progress_cs);
    while (!filter->stopping && filter->video_time < time - AUDIO_LEAD)
    {
        /* the limit is only about memory: never hold the sound for a video branch which stays blocked */
        if (!SleepConditionVariableCS(&filter->progress_cv, &filter->progress_cs, 1000)) break;
    }
    LeaveCriticalSection(&filter->progress_cs);
}

static DWORD WINAPI read_thread(void *arg)
{
    struct pw_asf_pin *pin = arg;
    struct pw_asf_filter *filter = pin->filter;
    BOOL downstream = FALSE;
    unsigned int delivered = 0;
    HRESULT hr = S_OK;

    IPin_NewSegment(pin->source.pin.peer, filter->start, filter->stop, 1.0);

    while (!filter->stopping)
    {
        DWORD actual_stream = pin->stream_index, flags = 0, length = 0;
        LONGLONG time = 0, duration = 0;
        IMFMediaBuffer *mf_buffer;
        IMFSample *mf_sample = NULL;
        BYTE *src;

        hr = IMFSourceReader_ReadSample(filter->reader, pin->stream_index, 0, &actual_stream, &flags, &time, &mf_sample);
        if (SUCCEEDED(hr) && (flags & MF_SOURCE_READERF_ERROR)) hr = E_FAIL;
        if (FAILED(hr) || (flags & MF_SOURCE_READERF_ENDOFSTREAM))
        {
            if (mf_sample) IMFSample_Release(mf_sample);
            break;
        }
        if (!mf_sample) continue;
        if (time >= filter->stop)
        {
            IMFSample_Release(mf_sample);
            break;
        }

        if (FAILED(hr = IMFSample_ConvertToContiguousBuffer(mf_sample, &mf_buffer)))
        {
            IMFSample_Release(mf_sample);
            break;
        }
        if (SUCCEEDED(hr = IMFMediaBuffer_Lock(mf_buffer, &src, NULL, &length)))
        {
            if (FAILED(IMFSample_GetSampleDuration(mf_sample, &duration)) || duration <= 0)
                duration = pin->video ? ((VIDEOINFOHEADER *)pin->media_type.pbFormat)->AvgTimePerFrame :
                        audio_time(pin, length);
            if (pin->video) set_video_time(filter, time);
            else wait_for_video(filter, time);

            /* a seek lands on the key frame before the position: what ends before it is not shown */
            if (length && (!filter->start || time + duration > filter->start))
            {
                hr = deliver(pin, src, length, time - filter->start, time - filter->start + duration, !delivered);
                downstream = hr != S_OK && hr != VFW_E_BUFFER_OVERFLOW;
                if (hr == S_OK) delivered++;
            }
            IMFMediaBuffer_Unlock(mf_buffer);
        }
        IMFMediaBuffer_Release(mf_buffer);
        IMFSample_Release(mf_sample);
        if (hr != S_OK) break;
    }

    if (pin->video) set_video_time(filter, MAXLONGLONG);
    if (!filter->stopping)
    {
        /* A stream that cannot be read further ends here: without EndOfStream the program would wait for ever.
         * Not when the peer itself refused the sample. */
        if (!downstream) IPin_EndOfStream(pin->source.pin.peer);
        if (FAILED(hr)) ERR("PWASF %s stream failed samples=%u hr=%#lx\n", pin->video ? "video" : "audio", delivered, hr);
        else if (pwasf_traced()) ERR("PWASF %s stream ended samples=%u hr=%#lx\n", pin->video ? "video" : "audio", delivered, hr);
    }
    return 0;
}

static void stop_streams(struct pw_asf_filter *filter)
{
    struct pw_asf_pin *pins[] = {&filter->video, &filter->audio};
    unsigned int i;

    InterlockedExchange(&filter->stopping, 1);
    EnterCriticalSection(&filter->progress_cs);
    LeaveCriticalSection(&filter->progress_cs);
    WakeAllConditionVariable(&filter->progress_cv);
    for (i = 0; i < ARRAY_SIZE(pins); ++i)
        if (pins[i]->thread) IMemAllocator_Decommit(pins[i]->source.pAllocator);
    for (i = 0; i < ARRAY_SIZE(pins); ++i)
    {
        if (!pins[i]->thread) continue;
        /* cancels a read in progress; one that starts after this returns by itself */
        IMFSourceReader_Flush(filter->reader, pins[i]->stream_index);
        WaitForSingleObject(pins[i]->thread, INFINITE);
        CloseHandle(pins[i]->thread);
        pins[i]->thread = NULL;
    }
}

static HRESULT start_streams(struct pw_asf_filter *filter)
{
    struct pw_asf_pin *pins[] = {&filter->video, &filter->audio}, *first = NULL;
    unsigned int i;
    HRESULT hr;

    /* a stream without a connection would only fill the source's queue */
    IMFSourceReader_SetStreamSelection(filter->reader, MF_SOURCE_READER_ALL_STREAMS, FALSE);
    for (i = 0; i < ARRAY_SIZE(pins); ++i)
    {
        if (!pins[i]->available || !pins[i]->source.pin.peer) continue;
        IMFSourceReader_SetStreamSelection(filter->reader, pins[i]->stream_index, TRUE);
        if (!first) first = pins[i];
    }
    if (!first) return S_OK;

    filter->start = max(first->seek.llCurrent, 0);
    filter->stop = first->seek.llDuration && first->seek.llStop < first->seek.llDuration ? first->seek.llStop : MAXLONGLONG;
    if (filter->reader_used || filter->start)
    {
        PROPVARIANT position;

        PropVariantInit(&position);
        position.vt = VT_I8;
        position.hVal.QuadPart = filter->start;
        IMFSourceReader_Flush(filter->reader, MF_SOURCE_READER_ALL_STREAMS);
        if (FAILED(hr = IMFSourceReader_SetCurrentPosition(filter->reader, &GUID_NULL, &position)))
        {
            ERR("PWASF seek to %s failed hr=%#lx\n", wine_dbgstr_longlong(filter->start), hr);
            return hr;
        }
    }
    filter->reader_used = TRUE;
    filter->video_time = filter->video.available && filter->video.source.pin.peer ? filter->start : MAXLONGLONG;
    filter->stopping = 0;

    for (i = 0; i < ARRAY_SIZE(pins); ++i)
    {
        struct pw_asf_pin *pin = pins[i];

        if (!pin->available || !pin->source.pin.peer) continue;
        if (SUCCEEDED(hr = IMemAllocator_Commit(pin->source.pAllocator))
                && !(pin->thread = CreateThread(NULL, 0, read_thread, pin, 0, NULL)))
            hr = HRESULT_FROM_WIN32(GetLastError());
        if (FAILED(hr))
        {
            stop_streams(filter);
            return hr;
        }
    }
    return S_OK;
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

    return filter->reader ? start_streams(filter) : S_OK;
}

static HRESULT cleanup_stream(struct strmbase_filter *iface)
{
    stop_streams(impl_from_filter(iface));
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
        FreeMediaType(&pin->media_type);
        strmbase_seeking_cleanup(&pin->seek);
        strmbase_source_cleanup(&pin->source);
    }
    if (filter->reader) IMFSourceReader_Release(filter->reader);
    DeleteCriticalSection(&filter->progress_cs);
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
    HRESULT hr, video_hr, audio_hr;
    LONGLONG duration = 0;
    PROPVARIANT value;

    if (!path) return E_POINTER;
    if (filter->file_name) return E_FAIL;
    if (!(filter->file_name = wcsdup(path))) return E_OUTOFMEMORY;
    if (FAILED(hr = MFStartup(MF_VERSION, MFSTARTUP_FULL))) goto failed;
    filter->mf_started = TRUE;
    if (FAILED(hr = MFCreateSourceReaderFromURL(path, NULL, &filter->reader))) goto failed;
    IMFSourceReader_SetStreamSelection(filter->reader, MF_SOURCE_READER_ALL_STREAMS, FALSE);
    PropVariantInit(&value);
    if (SUCCEEDED(IMFSourceReader_GetPresentationAttribute(filter->reader, MF_SOURCE_READER_MEDIASOURCE,
            &MF_PD_DURATION, &value)) && value.vt == VT_UI8 && value.uhVal.QuadPart <= MAXLONGLONG)
        duration = value.uhVal.QuadPart;
    PropVariantClear(&value);

    video_hr = open_pin(&filter->video, duration);
    audio_hr = open_pin(&filter->audio, duration);
    if (SUCCEEDED(video_hr)) filter->pin_order[filter->pin_count++] = &filter->video;
    if (SUCCEEDED(audio_hr)) filter->pin_order[filter->pin_count++] = &filter->audio;
    if (!filter->pin_count)
    {
        hr = video_hr;
        goto failed;
    }
    BaseFilterImpl_IncrementPinVersion(&filter->filter);
    if (pwasf_traced()) ERR("PWASF opened %s video_hr=%#lx audio_hr=%#lx pins=%u duration=%s\n", debugstr_w(path),
            video_hr, audio_hr, filter->pin_count, wine_dbgstr_longlong(duration));
    return S_OK;

failed:
    ERR("PWASF cannot open %s hr=%#lx\n", debugstr_w(path), hr);
    if (filter->reader) IMFSourceReader_Release(filter->reader);
    filter->reader = NULL;
    free(filter->file_name);
    filter->file_name = NULL;
    if (filter->mf_started) MFShutdown();
    filter->mf_started = FALSE;
    return hr;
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
    strmbase_seeking_init(&filter->video.seek, &seeking_vtbl, seeking_change, seeking_change, seeking_change_rate);
    strmbase_seeking_init(&filter->audio.seek, &seeking_vtbl, seeking_change, seeking_change, seeking_change_rate);
    InitializeCriticalSection(&filter->progress_cs);
    InitializeConditionVariable(&filter->progress_cv);
    filter->video.filter = filter->audio.filter = filter;
    filter->video.video = TRUE;
    filter->file_source.lpVtbl = &file_source_vtbl;
    *out = &filter->filter.IUnknown_inner;
    return S_OK;
}
