# H.264 decoder transform: msmpeg2vdec.dll with FFmpeg

[English](H264_DECODER.md) | [Español](H264_DECODER-es.md)

Some programs decode H.264 themselves with Windows' decoder transform (`CLSID_MSH264DecoderMFT`, `msmpeg2vdec.dll`) instead of asking Media Foundation to play a file. World's End Club (Steam 1570020, Unity, 64-bit) does so through its video middleware, and crashed.

**Status:** checked on the host against Windows' own decoder. It has not run on a console yet, and World's End Club has not been tried with it.

## Why it failed

Wine's `msmpeg2vdec.dll` only creates `winegstreamer`'s decoder. The PS4 runtime has no GStreamer, so the program got no transform: World's End Club's log has `h264_decoder_create GStreamer doesn't support H.264 decoding`, followed by a read through a null pointer inside `cri_ware_unity.dll`. That the first causes the second is the likely explanation, not a confirmed one.

## What OrbisDesk ships

`tools/build-wmadmod-hw.py` builds `msmpeg2vdec.dll` for x86_64 and i386, together with [wmadmod.dll](WMA_DECODER.md). Both use the same `avcodec-pw-63.dll` and `avutil-pw-61.dll`, now with FFmpeg's `h264` decoder and parser and with Windows threads.

- **`native/msmpeg2vdec/pw_h264_ffmpeg.c`**: the decoding core, without any Windows dependency. It queues the samples, joins them into whole pictures, decodes them and copies the frames.
- **`native/msmpeg2vdec/h264_decoder.c`**: the `IMFTransform`. Its media types, attributes and stream information are those of Wine's `dlls/winegstreamer/video_decoder.c`. Its log messages start with `PWH264`.
- **Wine's `dlls/msmpeg2vdec/msmpeg2vdec.c`**, unchanged: the class object and the registration. The source is pinned by SHA-256.

`tools/build-wine-hardware.py` puts it in place of Wine's DLL in `system32`/`syswow64` and in the builtin folders. The prefix already has Wine's registration of this transform in both registry views; a prefix without it gets the same keys.

### Videos that Media Foundation plays

They do not use this transform. OrbisDesk's `winedmo` decodes H.264 inside the demuxer and gives I420 frames, so the Source Reader has nothing left to decode. That path is unchanged.

## What it does

| Area | Behaviour |
| --- | --- |
| Input | `H264` and `H264_ES`, Annex-B. A sample can hold a whole picture or a single NAL unit. `MF_MT_MPEG_SEQUENCE_HEADER` is used if it is Annex-B |
| Output | NV12, YV12, IYUV, I420 and YUY2, in memory buffers, 2D buffers or surfaces of the program's Direct3D device |
| Size | The first frame, and any change of size, cropping or range, gives `MF_E_TRANSFORM_STREAM_CHANGE`. The frame size is the coded one (1920x1088) and the display apertures have the visible part (1920x1080). A missing or wrong size in the input type is corrected in this way |
| Order and time | Frames come in display order with the time and duration of their own sample. Without times, they follow each other at the input type's frame rate |
| Drain and flush | A drain gives every pending frame. A flush drops them and keeps the parameter sets |
| Full queue | After 16 unread samples, `ProcessInput` returns `MF_E_NOTACCEPTING` |
| Damaged data | A picture that cannot be decoded is skipped, with one `PWH264` error in the log. FFmpeg conceals smaller damage |

### Not supported

- **10-bit, 4:2:2 and 4:4:4 H.264:** `ProcessOutput` fails with `MF_E_UNSUPPORTED_FORMAT` and logs it. There is no test clip for this case.
- **Samples with length prefixes (`avc1`) instead of Annex-B start codes.**
- **Hardware decoding.** The CPU does all the work, without assembly code. With a Direct3D device manager, the frames are copied to its surfaces.
- **The other exports of `msmpeg2vdec.dll`** (`GetH264DecoderFunctionTable`, `CVIDEOfilter_CreateInstance`), which are stubs in Wine too.

## Speed

On the development PC, a 1920x1080 High profile clip of about 18 Mbit/s took 20 ms per frame on one core, and 8 ms with the four threads the transform uses. The console's cores are much slower, so whether 1080p plays at full speed there is unknown. With `MF_LOW_LATENCY`, frames are not decoded in parallel, because that would delay them.

## Checked

- **Against Windows 11's decoder, x86_64 and i386:** `tests/h264_mft_test.c` runs the same calls on Windows and under host Wine, and prints each frame's time, duration, length and picture hash. The clips have B frames, at 176x144, 320x180, 1280x720 and 1920x1080. In 22 of 29 cases every line is the same. In two more, the frames are the same and the order of the calls or the stream changes differs: a drain in the middle, and a change of output format, where OrbisDesk follows Wine's tests. With the parameter sets only in the input type, Windows loses the pictures up to the next key frame and OrbisDesk gives them all. The other four have damaged or truncated data, which each decoder conceals in its own way; the number of frames is the same.
- **Wine's own H.264 transform tests, x86_64 and i386:** 19,351 checks and no failure, except five checks that Wine marks as expected to fail and that now pass. The Direct3D test was skipped, because host Wine had no graphics driver.
- **Direct3D 11:** the DLL was loaded on Windows itself, with a real device. The frames are the same as in memory buffers, in both architectures.
- **The core, with the address and undefined-behaviour sanitizers:** `tests/test_h264_decoder_host.py` compares 600 frames of `fixtures/h264/moving-blocks.h264` with Windows' and feeds the core truncated and damaged data, with drains and flushes at any point. A longer run of 5,600 rounds was clean too.
- **Existing playback:** the Source Reader's frames for an H.264 MP4 and two WMV files, and the results of Wine's WMA decoder tests, are the same with the DLLs from before and after this change.

Interlaced streams have not been tested. The clips are a synthetic moving pattern made for these tests with Windows' H.264 encoder.

To repeat the core's test, run `tools/build-wmadmod-hw.py` first, which unpacks FFmpeg:

```sh
python3 tests/test_h264_decoder_host.py
```

## Licences

FFmpeg stays LGPL-2.1-or-later: no GPL or nonfree option is enabled, and the builder stops if FFmpeg reports another licence. See [Third party](../THIRD_PARTY.md) and [release licenses](RELEASE_LICENSES.md).
