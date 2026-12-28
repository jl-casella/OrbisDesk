#!/usr/bin/env python3
# SPDX-License-Identifier: LGPL-2.1-or-later
"""Preserve the pinned wire ABI; specialize only checked scalar copies."""
def replace(text,old,new):
    if text.count(old)!=1:raise ValueError('CS codec context mismatch: '+old[:100])
    return text.replace(old,new)

def patch_codec(text):
    text=replace(text,'static int room(','''/* Configured before batch publication. The Unix decoder retains the old path. */
static int pw_cs_codec_fixed;
void pw_vk_codec_fixed_set(int enabled){pw_cs_codec_fixed=!!enabled;}
static void pw_cs_copy(void *dst,const void *src,size_t n)
{
 if(!pw_cs_codec_fixed){memcpy(dst,src,n);return;}
 switch(n){
 case 1:memcpy(dst,src,1);break;
 case 2:memcpy(dst,src,2);break;
 case 4:memcpy(dst,src,4);break;
 case 8:memcpy(dst,src,8);break;
 default:memcpy(dst,src,n);break;
 }
}
static int room(''')
    a=text.index('int pw_vk_codec_value(');b=text.index('/* Contiguous',a)
    return text[:a]+text[a:b].replace('memcpy(','pw_cs_copy(')+text[b:]

def patch_batch(text):
    text=replace(text,'static BOOL enabled,stats_enabled;', '''static BOOL enabled,stats_enabled,cs_trace;
extern void pw_vk_codec_fixed_set(int);
static DECLSPEC_ALIGN(8) UINT64 cs_collects,cs_collect_ticks,cs_replays,cs_replay_ticks;
static __thread UINT64 cs_calls,cs_bytes,cs_samples,cs_encode_ticks,cs_append_ticks,cs_last_report;
static __thread UINT64 cs_opcodes[9];
static void cs_codec_report(void)
{
 unsigned i;LARGE_INTEGER hz;QueryPerformanceFrequency(&hz);
 WINE_MESSAGE("PWCSCODEC version=1 tid=%lu calls=%llu bytes=%llu samples=%llu encode_ticks=%llu append_ticks=%llu qpf=%llu sampling=1024 cumulative=1\\n",
  GetCurrentThreadId(),cs_calls,cs_bytes,cs_samples,cs_encode_ticks,cs_append_ticks,(UINT64)hz.QuadPart);
 for(i=0;i<9;i++)if(cs_opcodes[i])WINE_MESSAGE("PWCSOP version=1 tid=%lu opcode=%u calls=%llu cumulative=1\\n",GetCurrentThreadId(),i,cs_opcodes[i]);
}''')
    text=replace(text,' char env[8];(void)o;(void)p;(void)ctx;', ''' char env[8];(void)o;(void)p;(void)ctx;
 cs_trace=GetEnvironmentVariableA("PW_CS_TRACE",env,sizeof(env))==1&&env[0]=='1';
 pw_vk_codec_fixed_set(GetEnvironmentVariableA("PW_CS_CODEC_FIXED",env,sizeof(env))==1&&env[0]=='1');''')
    text=replace(text,'   wire=p->wire;bytes=0;opcode=0;', '''   LARGE_INTEGER cs_a,cs_b,cs_c;BOOL cs_sample=cs_trace&&!(cs_calls%1024);
   if(cs_sample)QueryPerformanceCounter(&cs_a);
   wire=p->wire;bytes=0;opcode=0;''')
    text=replace(text,'   appended=bytes?pw_vk_spsc_append(&stream_sequence,&p->stream,opcode,wire,bytes):PW_VK_STREAM_INVALID;', '''   if(cs_sample)QueryPerformanceCounter(&cs_b);
   appended=bytes?pw_vk_spsc_append(&stream_sequence,&p->stream,opcode,wire,bytes):PW_VK_STREAM_INVALID;
   if(cs_trace){
    cs_calls++;cs_bytes+=bytes;cs_opcodes[opcode<8?opcode:8]++;
    if(cs_sample){QueryPerformanceCounter(&cs_c);cs_samples++;cs_encode_ticks+=cs_b.QuadPart-cs_a.QuadPart;cs_append_ticks+=cs_c.QuadPart-cs_b.QuadPart;}
   }''')
    text=replace(text,'''   if(appended==PW_VK_STREAM_OK){
    InterlockedExchange(&p->publishing,0);return STATUS_SUCCESS;''','''   if(appended==PW_VK_STREAM_OK){
    InterlockedExchange(&p->publishing,0);
    /* Never log while publication or mapping locks can hold up a drain. */
    if(cs_trace&&(!cs_last_report||cs_calls-cs_last_report>=16384)){cs_last_report=cs_calls;cs_codec_report();}
    return STATUS_SUCCESS;''')
    text=replace(text,' collect(&bytes,&records);', ''' LARGE_INTEGER cs_a,cs_b,cs_c;
 if(cs_trace)QueryPerformanceCounter(&cs_a);
 collect(&bytes,&records);
 if(cs_trace){QueryPerformanceCounter(&cs_b);cs_collects++;cs_collect_ticks+=cs_b.QuadPart-cs_a.QuadPart;}''')
    text=replace(text,' status=raw_call(unix_pw_vk_batch,&p);if(status)fatal_at(__LINE__,status);', ''' status=raw_call(unix_pw_vk_batch,&p);if(status)fatal_at(__LINE__,status);
 if(cs_trace){QueryPerformanceCounter(&cs_c);cs_replays++;cs_replay_ticks+=cs_c.QuadPart-cs_b.QuadPart;}''')
    text=replace(text,'  fallback_snapshot(ordinal);', '''  if(cs_trace&&(ordinal==1||!(ordinal%300))){
   LARGE_INTEGER hz;QueryPerformanceFrequency(&hz);cs_codec_report();
   WINE_MESSAGE("PWCSREPLAY version=1 scope=process present=%llu collects=%llu collect_ticks=%llu replays=%llu replay_ticks=%llu qpf=%llu cumulative=1 inclusive=1\\n",
    ordinal,cs_collects,cs_collect_ticks,cs_replays,cs_replay_ticks,(UINT64)hz.QuadPart);
  }
  fallback_snapshot(ordinal);''')
    return text
