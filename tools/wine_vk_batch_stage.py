#!/usr/bin/env python3
# SPDX-License-Identifier: LGPL-2.1-or-later
"""vk_batch_stage (off by default): 32-bit Vulkan calls are written once, straight into the batch that is replayed.

With vk_batch_run a call is still encoded into a per-thread buffer, copied into that thread's ring with a global
ticket, and copied again into the drain's scratch. With PW_VK_BATCH_STAGE=1 every thread encodes in place into one
buffer (platform/ps4/pw_vk_stage.h) under a short lock and the drain swaps it for a second one:
- the lock order is the call order, across threads too, so nothing has to be merged and no thread holds calls back;
- a synchronous call, a full buffer and the end of a guest drain exactly what they drained before;
- the wire format, the framing check and the semantic preflight of the whole batch before anything runs stay; the
  second pass does not repeat the framing check nor the check of the fixed records the first pass just accepted.
Applied after tools/wine_vk_batch_run.py; the ring paths do not change with 0."""
import shutil
from pathlib import Path

HEADER = Path(__file__).resolve().parents[1] / 'platform/ps4/pw_vk_stage.h'


def replace(text, old, new):
    if text.count(old) != 1 or new in text:
        raise ValueError('Vulkan batch stage context mismatch: ' + old[:90])
    return text.replace(old, new)


STAGE = '''/* vk_batch_stage (tools/wine_vk_batch_stage.py) */
static BOOL thread_gone(DWORD tid);
static void stage_lock(void)
{
 DWORD tid=GetCurrentThreadId();unsigned spins=0;
 while(!pw_vk_stage_try(&stage,tid)){
  DWORD holder=atomic_load_explicit(&stage.owner,memory_order_relaxed);
  /* its own: a fault inside an encode unwound past the release; no record was committed */
  if(holder==tid)return;
  if(++spins<64)YieldProcessor();
  else if(spins<128)SwitchToThread();
  else{Sleep(1);if(holder&&!(spins&255)&&thread_gone(holder)&&pw_vk_stage_steal(&stage,holder,tid))return;}
 }
}
static void stage_collect(size_t *bytes,size_t *records)
{
 uint64_t next;
 *bytes=*records=0;
 if(!pw_vk_stage_pending(&stage)){enqueued_total=next_replay-1;empty_collect_skips++;return;}
 stage_lock();scratch=pw_vk_stage_take(&stage,bytes,&next);pw_vk_stage_release(&stage);
 *records=(size_t)(next-next_replay);next_replay=next;enqueued_total=next-1;
}
'''

APPEND = '''/* OK: the call is in the batch. FULL: drain and try again. INVALID: it has to run by itself. */
static int stage_append(unsigned int code,void *args)
{
 unsigned char *wire;uint32_t room,opcode=0;size_t bytes=0;
 stage_lock();
 if(InterlockedCompareExchange(&quiescing,0,0)){pw_vk_stage_release(&stage);return PW_VK_STREAM_INVALID;}
 if(!(wire=pw_vk_stage_payload(&stage,4096,&room))){pw_vk_stage_release(&stage);return PW_VK_STREAM_FULL;}
 if(!encode(code,args,wire,&bytes,&opcode)){
  bytes=0;
  if(opcode_mask==0x7f&&pw_vk_generated_encode_templates(code,args,wire+4,room-4,&bytes,template_snapshot,template_device(code,args))){
   memcpy(wire,&code,4);bytes+=4;opcode=PW_VK_BATCH_GENERATED_OPCODE;
  }else bytes=0;
 }
 if(bytes){retire_template(code,args);pw_vk_stage_commit(&stage,opcode,(uint32_t)bytes);}
 pw_vk_stage_release(&stage);
 if(!bytes)return PW_VK_STREAM_INVALID;
 if(cs_trace){
  cs_calls++;cs_bytes+=bytes;cs_opcodes[opcode<8?opcode:8]++;
  if(!cs_last_report||cs_calls-cs_last_report>=16384){cs_last_report=cs_calls;cs_codec_report();}
 }
 return PW_VK_STREAM_OK;
}
static NTSTATUS pw_vk_batch_call_core(unsigned int code,void *args)
{
'''


def patch_pe(text):
    text = replace(text, '#include "pw_vk_spsc.h"\n', '#include "pw_vk_spsc.h"\n#include "pw_vk_stage.h"\n')
    text = replace(text, 'static BOOL batch_run; /*', 'static BOOL batch_stage;static struct pw_vk_stage stage; /* tools/wine_vk_batch_stage.py */\n'
                   'static BOOL batch_run; /*')
    text = replace(text, 'static void collect(size_t *bytes,size_t *records)\n{\n',
                   STAGE + 'static void collect(size_t *bytes,size_t *records)\n{\n')
    text = replace(text, ' *bytes=*records=0;\n /* Preserve the exact accepted-prefix snapshot.',
                   ' if(batch_stage){stage_collect(bytes,records);return;}\n'
                   ' *bytes=*records=0;\n /* Preserve the exact accepted-prefix snapshot.')
    text = replace(text, ' InterlockedExchange(&quiescing,1);n=producers(list);\n',
                   ' InterlockedExchange(&quiescing,1);n=producers(list);\n'
                   ' if(batch_stage){stage_lock();pw_vk_stage_release(&stage);} /* whoever was inside is done */\n')
    text = replace(text, ' pending=next_replay<=pw_vk_spsc_marker(&stream_sequence);\n',
                   ' pending=batch_stage?pw_vk_stage_pending(&stage):next_replay<=pw_vk_spsc_marker(&stream_sequence);\n')
    # the threads of the guest that ends may never have had a ring: what they left is in the buffer
    text = replace(text, ' if(!ended){leave();return;}\n', ''' if(batch_stage){
  DWORD holder=atomic_load_explicit(&stage.owner,memory_order_relaxed);
  if(holder&&thread_gone(holder)&&pw_vk_stage_steal(&stage,holder,GetCurrentThreadId())){publishing=1;pw_vk_stage_release(&stage);}
  first=next_replay;flush_call(unix_count,NULL);
  ERR("PW_VK_BATCH guest_end stage replayed=%u abandoned=%u ended=%u\\n",(unsigned)(next_replay-first),publishing,ended);
  leave();return;
 }
 if(!ended){leave();return;}
''')
    text = replace(text, 'static NTSTATUS pw_vk_batch_call_core(unsigned int code,void *args)\n{\n', APPEND)
    text = replace(text, ' /* The replay gate is not part of the normal producer path. */\n if(negotiated&&',
                   ''' if(batch_stage){
  int staged=PW_VK_STREAM_INVALID;
  if(negotiated&&!pw_vk_stream_call_unsafe(code,args)&&!pw_vk_batch_allocator(code,args))staged=stage_append(code,args);
  if(deferred)ReleaseSRWLockShared(&mapping_lock);
  if(staged==PW_VK_STREAM_OK)return STATUS_SUCCESS;
  if(staged==PW_VK_STREAM_FULL){
   enter();full_total++;flush_call(unix_count,NULL);leave();
   return pw_vk_batch_call(code,args);
  }
 }else
 /* The replay gate is not part of the normal producer path. */
 if(negotiated&&''')
    text = replace(text, ' scratch=heap_alloc(PW_VK_BATCH_SCRATCH);\n',
                   ''' batch_stage=GetEnvironmentVariableA("PW_VK_BATCH_STAGE",env,sizeof(env))==1&&env[0]=='1';
 if(batch_stage){ /* two buffers of a ring's size instead of the 16 MiB scratch */
  unsigned char *two=heap_alloc(2*PW_VK_BATCH_ARENA+64);
  if(two){two=(unsigned char *)(((ULONG_PTR)two+63)&~(ULONG_PTR)63);pw_vk_stage_init(&stage,two,two+PW_VK_BATCH_ARENA,PW_VK_BATCH_ARENA);scratch=two;}
  else batch_stage=FALSE;
 }
 if(!batch_stage)scratch=heap_alloc(PW_VK_BATCH_SCRATCH);
''')
    return replace(text, 'ERR("PW_VK_BATCH on=%u stats=%u run=%u (OrbisDesk 04.34)\\n",enabled,stats_enabled,batch_run);',
                   'ERR("PW_VK_BATCH on=%u stats=%u run=%u stage=%u (OrbisDesk 04.34)\\n",enabled,stats_enabled,batch_run,batch_stage);')


def patch_unix(text):
    text = replace(text, 'int pw_wine_vk_replay(uint32_t op,const void *wire,size_t bytes)\n{',
                   'static int replay_fixed(uint32_t op,const void *wire,size_t bytes,int checked)\n{')
    text = replace(text, 'if(bytes>sizeof(storage)||!pw_vk_wire_validate(op,wire,bytes))return 0;',
                   'if(bytes>sizeof(storage)||(!checked&&!pw_vk_wire_validate(op,wire,bytes)))return 0;')
    text = replace(text, ' default:return 0;\n }\n return 1;\n}\n', ''' default:return 0;
 }
 return 1;
}
int pw_wine_vk_replay(uint32_t op,const void *wire,size_t bytes){return replay_fixed(op,wire,bytes,0);}
/* the environment of the launcher, as batch_run() below */
static int batch_stage(void)
{
 static int state;
 int now=__atomic_load_n(&state,__ATOMIC_RELAXED);
 if(!now){const char *env=getenv("PW_VK_BATCH_STAGE");now=env&&!strcmp(env,"1")?2:1;__atomic_store_n(&state,now,__ATOMIC_RELAXED);}
 return now==2;
}
''')
    # only the second pass: preflight() has accepted every record of this batch by then
    text = replace(text, 'return !pw_wine_vk_replay(r->opcode,r->payload,r->payload_bytes);',
                   'return !replay_fixed(r->opcode,r->payload,r->payload_bytes,batch_stage());')
    return replace(text, '(batch_run()?pw_vk_stream_replay_validated:', '(batch_run()||batch_stage()?pw_vk_stream_replay_validated:')


def patch_tree(src):
    shutil.copyfile(HEADER, src / HEADER.name)
    for name, step in (('pw_vk_batch_pe.c', patch_pe), ('pw_vk_batch_unix.c', patch_unix)):
        path = src / name
        path.write_text(step(path.read_text()))
