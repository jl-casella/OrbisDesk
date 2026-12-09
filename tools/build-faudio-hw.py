#!/usr/bin/env python3
# SPDX-License-Identifier: LGPL-2.1-or-later
"""Build Wine's XAudio2 DLLs (xaudio2_0 to xaudio2_9), 32-bit (PE32) and 64-bit (PE64), with a revised FAudio.

05.97 (Far Cry 3, DX9 and DX11): the game ended about 70 s into play with an object of its own overwritten.
The garbage values in its vtable pointers (0x38000000, 0xb9900000, 0xba8c0000, 0xbb9a0000) are 16-bit PCM
samples converted to float (1/32768, -9/32768, -35/32768, -154/32768). Without xaudio2_7.dll the game ran
over 6 minutes (W303 run-0171). The writer is FAudio's FAudio_INTERNAL_DecodeBuffers (libs/faudio, bundled
in the pinned Wine tree): it took its destination in the engine's shared decode buffer, and the queued
buffer, before start_buffer(). start_buffer() releases the source, send and buffer locks to call the
game's OnBufferStart. A game thread that creates a source voice meanwhile grows that shared buffer
(resize_decoded_audio_buffer, a realloc under the source lock); one that submits a buffer can move the
queue (array_reserve). The decode then wrote the samples through the old pointer, into freed heap memory
the game had already reused.
The destination and the queued buffer are now taken after start_buffer(). 05.98: end_buffer() had the
same fault after OnLoopEnd (a 4-byte zero through the old queue), fixed the same way.

Method of build-dxgi-hw.py: the pinned source is copied to an overlay and revised there, and the
objects are built with the exact commands of the pinned Wine build (make -n), with the overlay
source and separate outputs. FAudio is a static library linked into each XAudio2 DLL, so the library
is rebuilt and every xaudio2_N.dll is linked again for both architectures.
Output: out/faudio-hw/<arch>/xaudio2_N.dll and manifest.json; tools/build-wine-hardware.py puts them in
syswow64 (i386) and system32 (x86_64) over the unrevised ones from tools/stage-wine-i386.py (W261).
"""
import hashlib,json,pathlib,shutil,subprocess
ROOT=pathlib.Path(__file__).resolve().parents[1]
SOURCE=ROOT/'.deps/wine/source';BUILD=ROOT/'.deps/wine/runtime/build'
overlay=ROOT/'.deps/wine/faudio-hw-overlay';work=ROOT/'build/faudio-hw';out=ROOT/'out/faudio-hw'
UNIT='FAudio_internal'
ARCHES=('i386-windows','x86_64-windows')
DLLS=tuple(f'xaudio2_{n}' for n in range(10))
def sha(path):return hashlib.sha256(pathlib.Path(path).read_bytes()).hexdigest()
commit=subprocess.check_output(['git','-C',str(SOURCE),'rev-parse','HEAD'],text=True).strip()
if commit!=json.loads((ROOT/'sources.lock.json').read_text())['sources']['wine']['commit']:
    raise SystemExit('Wine source is not the pinned revision')
if overlay.exists():shutil.rmtree(overlay)
shutil.copytree(SOURCE/'libs/faudio/src',overlay)
if work.exists():shutil.rmtree(work)
for folder in (work,out):folder.mkdir(parents=True,exist_ok=True)
revisions=[]
def revise(path,old,new,why):
    target=overlay/path;text=target.read_text()
    if text.count(old)!=1:raise SystemExit('Unexpected context in '+path+': '+old[:60])
    target.write_text(text.replace(old,new));revisions.append({'path':path,'why':why})

revise(UNIT+'.c','''	while (decoded < *toDecode && voice->src.queued_buffer_count)
	{
		float *dst = voice->audio->decoded_audio + (decoded * voice->src.format->nChannels);
		struct queued_buffer *buffer = &voice->src.queued_buffers[0];
		uint32_t decode_count;

		try_collect_unaligned_data(voice);

		/* Start-of-buffer behavior */
		start_buffer(voice, buffer);
''','''	while (decoded < *toDecode && voice->src.queued_buffer_count)
	{
		float *dst;
		struct queued_buffer *buffer;
		uint32_t decode_count;

		try_collect_unaligned_data(voice);

		/* Start-of-buffer behavior */
		start_buffer(voice, &voice->src.queued_buffers[0]);

		/* OrbisDesk 05.97 (Far Cry 3): start_buffer() drops the locks for OnBufferStart. Meanwhile
		 * another thread can grow the shared decode buffer (a new source voice) or move the queue
		 * (a submitted buffer), so both are taken only now. Before, the samples went through the
		 * old pointers into freed memory the game had reused (tools/build-faudio-hw.py). */
		if (!voice->src.queued_buffer_count)
			break;
		buffer = &voice->src.queued_buffers[0];
		dst = voice->audio->decoded_audio + (decoded * voice->src.format->nChannels);
''','The decode destination and the queued buffer are taken after OnBufferStart, which runs unlocked.')
# 05.98 (05.97 run-0172: Far Cry 3 DX11 still ended, ~50 s in, on a NULL written into DXVK's 32-bit d3d11 state): the
# loop branch of end_buffer() wrote first_block_offset = 0 through the queued buffer it took before OnLoopEnd, which
# also runs unlocked; a buffer submitted from the callback can move the queue (array_reserve). The game loops its
# ambient sounds, so OnLoopEnd runs all the time (XA2VCB_OnLoopEnd is in its xaudio2 frames, W303 run-0169).
revise(UNIT+'.c','''			callback->OnLoopEnd(callback, context);

			FAudio_PlatformLockMutex(voice->audio->sourceLock);
			LOG_MUTEX_LOCK(voice->audio, voice->audio->sourceLock)

			FAudio_PlatformLockMutex(voice->sendLock);
			LOG_MUTEX_LOCK(voice->audio, voice->sendLock)

			FAudio_PlatformLockMutex(voice->src.bufferLock);
			LOG_MUTEX_LOCK(voice->audio, voice->src.bufferLock)
		}

		buffer->first_block_offset = 0;
		return;''','''			callback->OnLoopEnd(callback, context);

			FAudio_PlatformLockMutex(voice->audio->sourceLock);
			LOG_MUTEX_LOCK(voice->audio, voice->audio->sourceLock)

			FAudio_PlatformLockMutex(voice->sendLock);
			LOG_MUTEX_LOCK(voice->audio, voice->sendLock)

			FAudio_PlatformLockMutex(voice->src.bufferLock);
			LOG_MUTEX_LOCK(voice->audio, voice->src.bufferLock)

			/* OrbisDesk 05.98: OnLoopEnd ran unlocked and may have moved the queue */
			if (!voice->src.queued_buffer_count)
				return;
			buffer = &voice->src.queued_buffers[0];
		}

		buffer->first_block_offset = 0;
		return;''','The loop end resets first_block_offset through the queue head taken after OnLoopEnd, which runs unlocked.')

manifest={'schema_version':1,'builder_sha256':sha(__file__),'wine_commit':commit,'revisions':revisions,'modules':{}}
for ARCH in ARCHES:
    arch_work=work/ARCH;arch_work.mkdir(parents=True,exist_ok=True)
    (out/ARCH).mkdir(parents=True,exist_ok=True)
    lib=f'libs/faudio/{ARCH}/libfaudio.a';obj=f'libs/faudio/{ARCH}/src/{UNIT}.o'
    commands=[];linked=set()
    for dll in DLLS:
        dry=subprocess.run(['make','-n',f'-W../../source/libs/faudio/src/{UNIT}.c',f'dlls/{dll}/{ARCH}/{dll}.dll'],
                           cwd=BUILD,capture_output=True,text=True,check=True).stdout.replace('\\\n',' ')
        for line in dry.splitlines():
            if not line.strip():continue
            is_lib=f'-o {lib}' in line;is_obj=f'-o {obj}' in line;is_dll=f'-o dlls/{dll}/{ARCH}/{dll}.dll' in line
            if not (is_lib or is_obj or is_dll):continue
            line=line.replace(f'../../source/libs/faudio/src/{UNIT}.c',str(overlay/(UNIT+'.c')))
            line=line.replace(obj,str(arch_work/(UNIT+'.o'))).replace(lib,str(arch_work/'libfaudio.a'))
            line=line.replace(f'dlls/{dll}/{ARCH}/{dll}.dll',str(arch_work/(dll+'.dll')))
            if (is_lib or is_obj) and line in commands:continue
            commands.append(line)
            if is_dll:linked.add(dll)
    if linked!=set(DLLS) or not any(str(overlay/(UNIT+'.c')) in c for c in commands) or not any(str(arch_work/'libfaudio.a')+' ' in c+' ' for c in commands):
        raise SystemExit(f'make -n did not give the FAudio commands for {ARCH}: linked {sorted(linked)}')
    for command in commands:
        run=subprocess.run(command,shell=True,cwd=BUILD,capture_output=True,text=True)
        if run.returncode:raise SystemExit(command[:300]+'\n'+run.stdout+run.stderr)
    for dll in DLLS:
        built=arch_work/(dll+'.dll');target=out/ARCH/(dll+'.dll')
        shutil.copyfile(built,target)
        manifest['modules'].setdefault(ARCH,{})[dll+'.dll']={'path':f'{ARCH}/{dll}.dll','sha256':sha(target)}
    manifest.setdefault('commands',{})[ARCH]=commands
(out/'manifest.json').write_text(json.dumps(manifest,indent=2)+'\n')
print(json.dumps({arch:len(m) for arch,m in manifest['modules'].items()}))
