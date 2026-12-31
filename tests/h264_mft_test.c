/* SPDX-License-Identifier: LGPL-2.1-or-later */
/* Drives CLSID_MSH264DecoderMFT the way a program that owns the transform does, and prints what comes out. The same
 * executable runs on Windows (the reference) and under Wine with OrbisDesk's msmpeg2vdec.dll; the two outputs are
 * compared line by line (docs/H264_DECODER.md).
 *
 *   h264_mft_test CLIP.h264 FORMAT [option ...]
 *
 * CLIP.h264 is an Annex-B stream; CLIP.h264.txt has one "size time decode-time" line for each sample, in 100 ns units.
 * FORMAT: NV12, YV12, IYUV, I420, YUY2. Options:
 *   declare=WxH  frame size of the input type (default: none)     lowlat     set MF_LOW_LATENCY
 *   notime       samples without time stamps                      2d         2D output buffers
 *   nal          one NAL unit in each sample                      flush=N    flush after N frames, then start again
 *   drain=N      drain after N samples, then go on                seqhdr     parameter sets in the input type only
 *   cut=N        stop the stream after N bytes                    noise=N    overwrite one byte in every N
 *   d3d11        give the transform a D3D11 device manager        switch=N   change to YUY2 after N frames
 *   dll=PATH     take the transform from this DLL                nohash     do not read the pictures (to measure speed)
 *   quiet        only the last line                               ignore     go on after a stream change without a new type */
#define COBJMACROS
#define _WIN32_WINNT 0x0a00
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <windows.h>
#include <initguid.h>
#include <d3d11.h>
#include <d3d10.h>
#include <mfapi.h>
#include <mferror.h>
#include <mfidl.h>
#include <mftransform.h>

DEFINE_GUID(CLSID_H264Decoder, 0x62ce7e72, 0x4c71, 0x4d20, 0xb1, 0x5d, 0x45, 0x28, 0x31, 0xa8, 0x7d, 0x9d);
/* IID_ID3D10Multithread, not in every import library */
DEFINE_GUID(Multithread, 0x9b7e4e00, 0x342c, 0x4106, 0xa1, 0x9f, 0x4f, 0x27, 0x04, 0xf6, 0x89, 0xf0);
DEFINE_GUID(LOW_LATENCY, 0x9c27891a, 0xed7a, 0x40e1, 0x88, 0xe8, 0xb2, 0x27, 0x27, 0xa0, 0x24, 0xee);

#define CHECK(call) do {HRESULT hr_ = (call); if (FAILED(hr_)) {printf("FAILED line %d %s: %08lx\n", __LINE__, #call, hr_); return 1;}} while (0)

/* not in every import library */
static HRESULT (WINAPI *create_2d_buffer)(DWORD, DWORD, DWORD, BOOL, IMFMediaBuffer **);
static HRESULT (WINAPI *create_device_manager)(UINT *, IMFDXGIDeviceManager **);
static IMFTransform *transform;
static unsigned int format, width, height, changes, frames, digest = 2166136261u;
static MFVideoArea shown;
static int quiet, nohash, use_2d, ignore_changes;
static IMFMediaType *output_type;

static unsigned int hash(unsigned int value, const BYTE *data, size_t size)
{
    while (size--) value = (value ^ *data++) * 16777619u;
    return value;
}

static HRESULT choose_output(void)
{
    IMFMediaType *type;
    UINT32 size, i;
    UINT64 pair;
    HRESULT hr;
    GUID subtype;

    for (i = 0; SUCCEEDED(hr = IMFTransform_GetOutputAvailableType(transform, 0, i, &type)); i++)
    {
        IMFMediaType_GetGUID(type, &MF_MT_SUBTYPE, &subtype);
        if (subtype.Data1 == format) break;
        IMFMediaType_Release(type);
    }
    if (FAILED(hr)) return hr;
    IMFMediaType_GetUINT64(type, &MF_MT_FRAME_SIZE, &pair);
    width = pair >> 32;
    height = (UINT32)pair;
    memset(&shown, 0, sizeof(shown));
    if (FAILED(IMFMediaType_GetBlob(type, &MF_MT_MINIMUM_DISPLAY_APERTURE, (BYTE *)&shown, sizeof(shown), &size)))
    {
        shown.Area.cx = width;
        shown.Area.cy = height;
    }
    hr = IMFTransform_SetOutputType(transform, 0, type, 0);
    if (!quiet) printf("output %ux%u shown %ldx%ld+%d+%d hr %08lx\n", width, height, shown.Area.cx, shown.Area.cy,
            shown.OffsetX.value, shown.OffsetY.value, hr);
    if (output_type) IMFMediaType_Release(output_type);
    output_type = type;
    return hr;
}

/* the pixels the aperture shows, whatever the pitch is */
static unsigned int hash_frame(const BYTE *data, unsigned int pitch)
{
    unsigned int value = 2166136261u, w = shown.Area.cx, h = shown.Area.cy, y;
    const BYTE *chroma = data + (size_t)pitch * height;

    if (nohash) return 0;

    if (format == MAKEFOURCC('Y','U','Y','2'))
    {
        for (y = 0; y < h; y++) value = hash(value, data + (size_t)y * pitch, 2 * w);
        return value;
    }
    for (y = 0; y < h; y++) value = hash(value, data + (size_t)y * pitch, w);
    if (format == MAKEFOURCC('N','V','1','2'))
        for (y = 0; y < h / 2; y++) value = hash(value, chroma + (size_t)y * pitch, w);
    else
        for (y = 0; y < height; y++)
            if (y % (height / 2) < h / 2) value = hash(value, chroma + (size_t)y * (pitch / 2), w / 2);
    return value;
}

/* 1: a frame, 0: more input is needed, -1: error */
static int read_output(void)
{
    MFT_OUTPUT_DATA_BUFFER output = {0};
    IMFMediaBuffer *buffer = NULL;
    MFT_OUTPUT_STREAM_INFO info;
    LONGLONG time = -1, duration = -1;
    IMF2DBuffer *buffer_2d;
    unsigned int value = 0;
    DWORD status, length = 0;
    LONG pitch = 0;
    HRESULT hr;
    BYTE *data;

    CHECK(IMFTransform_GetOutputStreamInfo(transform, 0, &info));
    if (!(info.dwFlags & MFT_OUTPUT_STREAM_PROVIDES_SAMPLES))
    {
        CHECK(MFCreateSample(&output.pSample));
        if (use_2d) CHECK(create_2d_buffer(width, height, format, FALSE, &buffer));
        else CHECK(MFCreateMemoryBuffer(info.cbSize, &buffer));
        IMFSample_AddBuffer(output.pSample, buffer);
        IMFMediaBuffer_Release(buffer);
    }
    hr = IMFTransform_ProcessOutput(transform, 0, 1, &output, &status);
    if (hr == S_OK)
    {
        IMFSample_GetSampleTime(output.pSample, &time);
        IMFSample_GetSampleDuration(output.pSample, &duration);
        IMFSample_GetTotalLength(output.pSample, &length);
        IMFSample_GetBufferByIndex(output.pSample, 0, &buffer);
        if (SUCCEEDED(IMFMediaBuffer_QueryInterface(buffer, &IID_IMF2DBuffer, (void **)&buffer_2d)))
        {
            CHECK(IMF2DBuffer_Lock2D(buffer_2d, &data, &pitch));
            value = hash_frame(data, pitch);
            IMF2DBuffer_Unlock2D(buffer_2d);
            IMF2DBuffer_Release(buffer_2d);
        }
        else
        {
            CHECK(IMFMediaBuffer_Lock(buffer, &data, NULL, NULL));
            value = hash_frame(data, format == MAKEFOURCC('Y','U','Y','2') ? 2 * width : width);
            IMFMediaBuffer_Unlock(buffer);
        }
        IMFMediaBuffer_Release(buffer);
        digest = (digest ^ value) * 16777619u;
        if (!quiet) printf("frame %u time %lld duration %lld length %lu hash %08x\n", frames, time, duration, length, value);
        frames++;
    }
    if (output.pSample) IMFSample_Release(output.pSample);
    if (hr == S_OK) return 1;
    if (hr == MF_E_TRANSFORM_STREAM_CHANGE)
    {
        changes++;
        if (!quiet) printf("stream change, status %lx\n", output.dwStatus);
        if (ignore_changes)
        {
            IMFMediaType *type;
            UINT64 pair;
            UINT32 size;
            CHECK(IMFTransform_GetOutputAvailableType(transform, 0, 0, &type));
            IMFMediaType_GetUINT64(type, &MF_MT_FRAME_SIZE, &pair);
            width = pair >> 32;
            height = (UINT32)pair;
            CHECK(IMFMediaType_GetBlob(type, &MF_MT_MINIMUM_DISPLAY_APERTURE, (BYTE *)&shown, sizeof(shown), &size));
            IMFMediaType_Release(type);
            return 2;
        }
        return FAILED(choose_output()) ? -1 : 2;
    }
    if (hr == MF_E_TRANSFORM_NEED_MORE_INPUT) return 0;
    printf("ProcessOutput %08lx\n", hr);
    return -1;
}

static size_t next_nal(const BYTE *data, size_t size)
{
    size_t i;

    for (i = 3; i + 4 <= size; i++)
        if (!data[i] && !data[i + 1] && (data[i + 2] == 1 || (!data[i + 2] && data[i + 3] == 1))) return i;
    return size;
}

int main(int argc, char **argv)
{
    unsigned int declared_width = 0, declared_height = 0, flush = 0, drain = 0, cut = 0, noise = 0, change = 0, i;
    int lowlat = 0, notime = 0, nal = 0, seqhdr = 0, d3d11 = 0, ret = 0, attempts, rejected = 0;
    size_t size, offset = 0, start = 0, sample_end = 0;
    IMFAttributes *attributes;
    IMFMediaType *type;
    LONGLONG time = 0, decode_time;
    char name[MAX_PATH];
    const char *dll = NULL;
    FILE *file, *list;
    DWORD ticks;
    BYTE *data;

    if (argc < 3 || !(file = fopen(argv[1], "rb"))) return 2;
    setvbuf(stdout, NULL, _IOFBF, 1 << 16);
    fseek(file, 0, SEEK_END);
    size = ftell(file);
    rewind(file);
    data = malloc(size);
    if (fread(data, 1, size, file) != size) return 2;
    fclose(file);
    snprintf(name, sizeof(name), "%s.txt", argv[1]);
    if (!(list = fopen(name, "r"))) return 2;
    format = *(DWORD *)argv[2];
    for (i = 3; i < argc; i++)
    {
        sscanf(argv[i], "declare=%ux%u", &declared_width, &declared_height);
        sscanf(argv[i], "flush=%u", &flush);
        sscanf(argv[i], "drain=%u", &drain);
        sscanf(argv[i], "cut=%u", &cut);
        sscanf(argv[i], "noise=%u", &noise);
        sscanf(argv[i], "switch=%u", &change);
        if (!strcmp(argv[i], "lowlat")) lowlat = 1;
        if (!strcmp(argv[i], "notime")) notime = 1;
        if (!strcmp(argv[i], "nal")) nal = 1;
        if (!strcmp(argv[i], "2d")) use_2d = 1;
        if (!strcmp(argv[i], "seqhdr")) seqhdr = 1;
        if (!strcmp(argv[i], "d3d11")) d3d11 = 1;
        if (!strcmp(argv[i], "quiet")) quiet = 1;
        if (!strcmp(argv[i], "ignore")) ignore_changes = 1;
        if (!strcmp(argv[i], "nohash")) nohash = 1;
        if (!strncmp(argv[i], "dll=", 4)) dll = argv[i] + 4;
    }
    if (cut && cut < size) size = cut;
    for (offset = 200; noise && offset < size; offset += noise) data[offset] ^= 0x55;

    create_2d_buffer = (void *)GetProcAddress(GetModuleHandleA("mfplat.dll"), "MFCreate2DMediaBuffer");
    create_device_manager = (void *)GetProcAddress(GetModuleHandleA("mfplat.dll"), "MFCreateDXGIDeviceManager");
    CHECK(CoInitializeEx(NULL, COINIT_MULTITHREADED));
    CHECK(MFStartup(MF_VERSION, MFSTARTUP_FULL));
    if (dll)
    {
        HRESULT (WINAPI *get_class_object)(REFCLSID, REFIID, void **);
        IClassFactory *factory;
        HMODULE module = LoadLibraryExA(dll, NULL, LOAD_WITH_ALTERED_SEARCH_PATH);

        if (!module) {printf("cannot load %s: %lu\n", dll, GetLastError()); return 1;}
        get_class_object = (void *)GetProcAddress(module, "DllGetClassObject");
        CHECK(get_class_object(&CLSID_H264Decoder, &IID_IClassFactory, (void **)&factory));
        CHECK(IClassFactory_CreateInstance(factory, NULL, &IID_IMFTransform, (void **)&transform));
    }
    else CHECK(CoCreateInstance(&CLSID_H264Decoder, NULL, CLSCTX_INPROC_SERVER, &IID_IMFTransform, (void **)&transform));
    CHECK(IMFTransform_GetAttributes(transform, &attributes));
    if (lowlat) IMFAttributes_SetUINT32(attributes, &LOW_LATENCY, 1);
    IMFAttributes_Release(attributes);
    if (d3d11)
    {
        IMFDXGIDeviceManager *manager;
        ID3D11Device *device;
        ID3D10Multithread *multithread;
        UINT token;

        CHECK(D3D11CreateDevice(NULL, D3D_DRIVER_TYPE_HARDWARE, NULL, D3D11_CREATE_DEVICE_VIDEO_SUPPORT, NULL, 0,
                D3D11_SDK_VERSION, &device, NULL, NULL));
        /* Windows' decoder uses the device from its own threads */
        CHECK(ID3D11Device_QueryInterface(device, &Multithread, (void **)&multithread));
        ID3D10Multithread_SetMultithreadProtected(multithread, TRUE);
        CHECK(create_device_manager(&token, &manager));
        CHECK(manager->lpVtbl->ResetDevice(manager, (IUnknown *)device, token));
        printf("d3d manager %08lx\n", IMFTransform_ProcessMessage(transform, MFT_MESSAGE_SET_D3D_MANAGER, (ULONG_PTR)manager));
    }
    CHECK(MFCreateMediaType(&type));
    IMFMediaType_SetGUID(type, &MF_MT_MAJOR_TYPE, &MFMediaType_Video);
    IMFMediaType_SetGUID(type, &MF_MT_SUBTYPE, &MFVideoFormat_H264);
    if (declared_width) IMFMediaType_SetUINT64(type, &MF_MT_FRAME_SIZE, (UINT64)declared_width << 32 | declared_height);
    IMFMediaType_SetUINT64(type, &MF_MT_FRAME_RATE, (UINT64)25 << 32 | 1);
    if (seqhdr)
    {
        /* everything before the first picture */
        while (start < size)
        {
            unsigned int kind = data[start + (data[start + 2] == 1 ? 3 : 4)] & 0x1f;
            if (kind && kind <= 5) break;
            start += next_nal(data + start, size - start);
        }
        IMFMediaType_SetBlob(type, &MF_MT_MPEG_SEQUENCE_HEADER, data, start);
    }
    CHECK(IMFTransform_SetInputType(transform, 0, type, 0));
    CHECK(choose_output());
    IMFTransform_ProcessMessage(transform, MFT_MESSAGE_NOTIFY_BEGIN_STREAMING, 0);
    IMFTransform_ProcessMessage(transform, MFT_MESSAGE_NOTIFY_START_OF_STREAM, 0);

    ticks = GetTickCount();
    offset = 0;
    for (i = 0; offset < size && ret >= 0; i++)
    {
        IMFMediaBuffer *buffer;
        IMFSample *sample;
        size_t end;
        DWORD bytes;
        HRESULT hr;
        BYTE *dst;

        if (offset >= sample_end)
        {
            if (fscanf(list, "%lu %lld %lld", &bytes, &time, &decode_time) != 3) break;
            sample_end = offset + bytes;
        }
        end = nal ? offset + next_nal(data + offset, sample_end - offset) : sample_end;
        if (end > size) end = size;
        if (seqhdr && offset < start) offset = min(start, end);
        if (offset == end) continue;

        CHECK(MFCreateSample(&sample));
        CHECK(MFCreateMemoryBuffer(end - offset, &buffer));
        IMFMediaBuffer_Lock(buffer, &dst, NULL, NULL);
        memcpy(dst, data + offset, end - offset);
        IMFMediaBuffer_Unlock(buffer);
        IMFMediaBuffer_SetCurrentLength(buffer, end - offset);
        IMFSample_AddBuffer(sample, buffer);
        IMFMediaBuffer_Release(buffer);
        if (!notime)
        {
            IMFSample_SetSampleTime(sample, time);
            IMFSample_SetSampleDuration(sample, 400000);
        }
        for (attempts = 0; (hr = IMFTransform_ProcessInput(transform, 0, sample, 0)) == MF_E_NOTACCEPTING && attempts < 4; attempts++)
        {
            rejected++;
            while ((ret = read_output()) > 0) {}
        }
        IMFSample_Release(sample);
        if (FAILED(hr)) printf("ProcessInput %u: %08lx\n", i, hr);
        offset = end;

        if (drain && i + 1 == drain) printf("drain %08lx\n", IMFTransform_ProcessMessage(transform, MFT_MESSAGE_COMMAND_DRAIN, 0));
        while ((ret = read_output()) > 0)
        {
            if (change && frames == change)
            {
                format = MAKEFOURCC('Y','U','Y','2');
                change = 0;
                CHECK(choose_output());
            }
            if (flush && frames == flush)
            {
                printf("flush %08lx\n", IMFTransform_ProcessMessage(transform, MFT_MESSAGE_COMMAND_FLUSH, 0));
                flush = 0;
                rewind(list);
                offset = sample_end = 0;
            }
        }
    }
    IMFTransform_ProcessMessage(transform, MFT_MESSAGE_NOTIFY_END_OF_STREAM, 0);
    IMFTransform_ProcessMessage(transform, MFT_MESSAGE_COMMAND_DRAIN, 0);
    if (!quiet) printf("draining\n");
    while (ret >= 0 && (ret = read_output()) > 0) {}
    printf("END frames %u changes %u size %ux%u shown %ldx%ld digest %08x%s\n", frames, changes, width, height,
            shown.Area.cx, shown.Area.cy, digest, ret < 0 ? " ERROR" : "");
    if (nohash) printf("%lu ms\n", GetTickCount() - ticks);
    if (output_type) IMFMediaType_Release(output_type);
    IMFMediaType_Release(type);
    printf("references left %lu\n", IMFTransform_Release(transform));
    MFShutdown();
    fflush(stdout);
    return ret < 0;
}
