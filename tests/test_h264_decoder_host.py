#!/usr/bin/env python3
"""Host checks of msmpeg2vdec.dll's H.264 decoder core (native/msmpeg2vdec/pw_h264_ffmpeg.c, docs/H264_DECODER.md).

Builds the pinned FFmpeg for Linux with the decoder and parser that tools/build-wmadmod-hw.py enables, and the core
with the address and undefined-behaviour sanitizers. Then:
  - every frame of fixtures/h264/moving-blocks.h264 (180x100 in a 192x112 coded picture, B frames) must have the pixels,
    time and duration that Windows' own decoder gave (moving-blocks.windows.txt, written by tests/h264_mft_test.c),
    in each output format, with one and four threads, with low latency, and with one NAL unit in each sample;
  - truncated and damaged data, and drains and flushes at any point, must neither crash nor stop the decoder.
Needs a host compiler, make and the FFmpeg source that tools/build-wmadmod-hw.py unpacks (build/wmadmod-hw/src)."""
import concurrent.futures,json,os,pathlib,re,subprocess,sys
ROOT=pathlib.Path(__file__).resolve().parents[1]
version=json.loads((ROOT/'tools/ffmpeg.lock.json').read_text())['ffmpeg']['version']
SOURCE=ROOT/'build/wmadmod-hw/src'/('ffmpeg-'+version)
WORK=ROOT/'build/h264-decoder-test';CLIP=ROOT/'fixtures/h264/moving-blocks.h264'
if not (SOURCE/'configure').is_file():raise SystemExit('missing input: %s (run tools/build-wmadmod-hw.py first)'%SOURCE)
jobs=max(2,min(8,os.cpu_count() or 2))
WORK.mkdir(parents=True,exist_ok=True)
SANITIZE='-fsanitize=address,undefined'
def run(command,**kw):return subprocess.run(list(map(str,command)),cwd=WORK,check=True,**kw)
if not (WORK/'libavcodec/libavcodec.a').is_file():
    with (WORK/'build.log').open('w') as log:
        run([os.path.relpath(SOURCE/'configure',WORK),'--disable-everything','--disable-autodetect','--disable-programs',
             '--disable-doc','--disable-avdevice','--disable-avformat','--disable-swscale','--disable-swresample',
             '--disable-avfilter','--disable-network','--disable-x86asm','--enable-decoder=h264','--enable-parser=h264',
             '--enable-pthreads','--extra-cflags=-fsanitize=address','--extra-ldflags=-fsanitize=address'],
            stdout=log,stderr=subprocess.STDOUT)
        run(['make','-j%d'%jobs],stdout=log,stderr=subprocess.STDOUT)
run(['cc','-g','-O1','-Wall','-Wextra','-Werror',SANITIZE,'-fno-sanitize-recover=all','-I',ROOT/'native/msmpeg2vdec','-I',WORK,
     '-I',SOURCE,'-o','h264_decoder_host',ROOT/'tests/h264_decoder_host.c',ROOT/'native/msmpeg2vdec/pw_h264_ffmpeg.c',
     'libavcodec/libavcodec.a','libavutil/libavutil.a','-lm','-lpthread'])
def host(*args):
    result=subprocess.run([str(WORK/'h264_decoder_host'),str(CLIP),*map(str,args)],capture_output=True,text=True,timeout=300)
    if result.returncode:raise SystemExit('FAILED %s\n%s%s'%(args,result.stdout[-2000:],result.stderr[-6000:]))
    return result.stdout.splitlines()

reference={};name=None
for line in CLIP.with_suffix('.windows.txt').read_text().splitlines():
    if line[0]=='#':name=line[2:];reference[name]=[];continue
    reference[name].append(re.fullmatch(r'frame \d+ time (\d+) duration (\d+) length \d+ hash (\w+)',line).groups())
def check(case):
    *got,errors=host('frames',*case)
    want=['time %s duration %s hash %s coded 192x112 shown 180x100'%frame for frame in reference[case[0]]]
    if got!=want or errors!='errors 0':
        wrong=[pair for pair in zip(got,want) if pair[0]!=pair[1]]
        raise SystemExit('FAILED %s: %d frames of %d, %s, first difference %s'%(case,len(got),len(want),errors,wrong[:1]))
    return len(got)
cases=[(fmt,threads,low,nal,padding) for fmt in ('NV12','YV12','I420','YUY2')
       for threads,low,nal,padding in ((1,0,0,0),(4,0,0,64),(1,1,0,0),(4,1,1,32),(4,0,1,0))]
assert all(len(frames)==30 for frames in reference.values()) and len(reference)==4
with concurrent.futures.ThreadPoolExecutor(jobs) as pool:
    print('%d cases, %d frames equal to Windows\' decoder'%(len(cases),sum(pool.map(check,cases))))
    for lines in pool.map(lambda seed:host('damage',seed,40),range(1,9)):print('damaged data:',lines[-1])
print('test_h264_decoder_host: ok')
