/* SPDX-License-Identifier: LGPL-2.1-or-later */
/* Included only in optrace.c. No allocations or output while ntsync is locked. */
#include "pw_cpu_diag.h"
#ifdef __ORBIS__
extern int32_t sceKernelOpen(const char *,int32_t,unsigned);
extern size_t sceKernelRead(int32_t,void *,size_t);
extern int32_t sceKernelClose(int32_t);
#endif
static unsigned pw_cpu_detail;
static __thread struct {
    unsigned depth, sampled;
    uint64_t sequence, begin, masked, waiting, acquired, releasing;
    uint64_t since, calls, nested, samples, invalid, mask, once, wait, hold, unmask, max_wait, max_hold;
} pw_cpu_locks;
static __thread struct {
    uint64_t since;
    struct {uint64_t calls,ticks,zero,relative,absolute,infinite,timeout,success,other;} op[PW_OP_COUNT];
    struct {uint64_t handle,caller,ticks;int64_t timeout;unsigned op,count,kind;int32_t status;} sample[8];
    unsigned samples;
} pw_cpu_waits;
static int pw_cpu_detail_parse(const char *data,size_t size)
{
    return (size==1&&data[0]=='1')||(size==2&&!memcmp(data,"1\n",2))||(size==3&&!memcmp(data,"1\r\n",3));
}
static void pw_cpu_diag_configure(void)
{
    char data[4];size_t used=0;int failed=0;
#ifdef __ORBIS__
    int fd=sceKernelOpen(PW_CPU_DETAIL_FILE,0,0);
    if(fd>=0) {
        while(used<sizeof(data)) {
            int64_t n=(int64_t)sceKernelRead(fd,data+used,sizeof(data)-used);
            if(n<0||(uint64_t)n>sizeof(data)-used) {failed=1;break;}
            if(!n)break;
            used+=(size_t)n;
        }
        sceKernelClose(fd);
    }
#else
    FILE *file=fopen(PW_CPU_DETAIL_FILE,"rb");
    if(file) {used=fread(data,1,sizeof(data),file);failed=ferror(file);fclose(file);}
#endif
    __atomic_store_n(&pw_cpu_detail,!failed&&pw_op_enabled&&pw_cpu_detail_parse(data,used),__ATOMIC_RELEASE);
    fprintf(stderr,"PWCPUDETAIL version=1 enabled=%u control=%s stride=64 wait_samples_per_thread=8 period_s=5\n",pw_cpu_detail,PW_CPU_DETAIL_FILE);
}
int pw_cpu_diag_enabled(void) {return __atomic_load_n(&pw_cpu_detail,__ATOMIC_ACQUIRE)!=0;}
uint64_t pw_cpu_diag_clock(void) {return PW_OPTRACE_READ_TSC();}
static void pw_cpu_diag_lock_flush(uint64_t now,unsigned tid)
{
    if(!pw_cpu_locks.since||now<pw_cpu_locks.since||now-pw_cpu_locks.since<5*pw_op_hz)return;
    fprintf(stderr,"PWLOCKDIAG version=1 wine_tid=%04x native_tid=%d end_us=%llu window_us=%llu stride=64 calls=%llu nested=%llu samples=%llu invalid=%llu mask_us=%llu once_us=%llu mutex_wait_us=%llu hold_us=%llu unlock_restore_us=%llu max_wait_us=%llu max_hold_us=%llu\n",
        tid,pthread_getthreadid_np(),(unsigned long long)sceKernelGetProcessTime(),(unsigned long long)pw_op_us(now-pw_cpu_locks.since),
        (unsigned long long)pw_cpu_locks.calls,(unsigned long long)pw_cpu_locks.nested,(unsigned long long)pw_cpu_locks.samples,(unsigned long long)pw_cpu_locks.invalid,
        (unsigned long long)pw_op_us(pw_cpu_locks.mask),(unsigned long long)pw_op_us(pw_cpu_locks.once),
        (unsigned long long)pw_op_us(pw_cpu_locks.wait),(unsigned long long)pw_op_us(pw_cpu_locks.hold),
        (unsigned long long)pw_op_us(pw_cpu_locks.unmask),(unsigned long long)pw_op_us(pw_cpu_locks.max_wait),(unsigned long long)pw_op_us(pw_cpu_locks.max_hold));
    pw_cpu_locks.calls=pw_cpu_locks.nested=pw_cpu_locks.samples=pw_cpu_locks.invalid=0;
    pw_cpu_locks.mask=pw_cpu_locks.once=pw_cpu_locks.wait=pw_cpu_locks.hold=pw_cpu_locks.unmask=0;
    pw_cpu_locks.max_wait=pw_cpu_locks.max_hold=0;pw_cpu_locks.since=now;
}
void pw_cpu_diag_lock_begin(void)
{
    if(!pw_cpu_diag_enabled())return;
    pw_cpu_locks.calls++;
    if(pw_cpu_locks.depth++) {pw_cpu_locks.nested++;return;}
    pw_cpu_locks.sampled=(pw_cpu_locks.sequence++%64)==0;
    if(pw_cpu_locks.sampled) {
        pw_cpu_locks.begin=pw_cpu_diag_clock();
        if(!pw_cpu_locks.since)pw_cpu_locks.since=pw_cpu_locks.begin;
    }
}
void pw_cpu_diag_lock_masked(void) {if(pw_cpu_locks.depth==1&&pw_cpu_locks.sampled)pw_cpu_locks.masked=pw_cpu_diag_clock();}
void pw_cpu_diag_lock_waiting(void) {if(pw_cpu_locks.depth==1&&pw_cpu_locks.sampled)pw_cpu_locks.waiting=pw_cpu_diag_clock();}
void pw_cpu_diag_lock_acquired(void) {if(pw_cpu_locks.depth==1&&pw_cpu_locks.sampled)pw_cpu_locks.acquired=pw_cpu_diag_clock();}
void pw_cpu_diag_lock_releasing(void) {if(pw_cpu_locks.depth==1&&pw_cpu_locks.sampled)pw_cpu_locks.releasing=pw_cpu_diag_clock();}
void pw_cpu_diag_lock_done(void)
{
    if(!pw_cpu_diag_enabled()||!pw_cpu_locks.depth||--pw_cpu_locks.depth)return;
    if(pw_cpu_locks.sampled) {
        int saved_errno=errno;
        uint64_t now=pw_cpu_diag_clock();
        if(pw_cpu_locks.masked<pw_cpu_locks.begin||pw_cpu_locks.waiting<pw_cpu_locks.masked||
           pw_cpu_locks.acquired<pw_cpu_locks.waiting||pw_cpu_locks.releasing<pw_cpu_locks.acquired||now<pw_cpu_locks.releasing) {
            pw_cpu_locks.invalid++;pw_cpu_locks.sampled=0;errno=saved_errno;return;
        }
        uint64_t wait=pw_cpu_locks.acquired-pw_cpu_locks.waiting,hold=pw_cpu_locks.releasing-pw_cpu_locks.acquired;
        pw_cpu_locks.samples++;
        pw_cpu_locks.mask+=pw_cpu_locks.masked-pw_cpu_locks.begin;
        pw_cpu_locks.once+=pw_cpu_locks.waiting-pw_cpu_locks.masked;
        pw_cpu_locks.wait+=wait;pw_cpu_locks.hold+=hold;pw_cpu_locks.unmask+=now-pw_cpu_locks.releasing;
        if(wait>pw_cpu_locks.max_wait)pw_cpu_locks.max_wait=wait;
        if(hold>pw_cpu_locks.max_hold)pw_cpu_locks.max_hold=hold;
        pw_cpu_locks.sampled=0;
        pw_cpu_diag_lock_flush(now,0); /* native-only workers also report, after unlock/mask restoration */
        errno=saved_errno;
    }
}
static void pw_cpu_diag_wait_prepare(struct pw_opstamp *s,uint64_t handle,unsigned count,const int64_t *timeout,uint64_t caller)
{
    if(!s->active||!pw_cpu_diag_enabled())return;
    s->detail=1;s->handle=handle;s->count=count;s->caller=caller;
    s->timeout=timeout?*timeout:0;
    s->timeout_kind=!timeout?0:!*timeout?1:*timeout<0?2:3;
}
static void pw_cpu_diag_wait_end(struct pw_opstamp s,unsigned op,int32_t status,uint64_t ticks)
{
    if(!s.detail||op>=PW_OP_COUNT)return;
    if(!pw_cpu_waits.since)pw_cpu_waits.since=s.tsc;
    pw_cpu_waits.op[op].calls++;pw_cpu_waits.op[op].ticks+=ticks;
    pw_cpu_waits.op[op].infinite+=s.timeout_kind==0;pw_cpu_waits.op[op].zero+=s.timeout_kind==1;
    pw_cpu_waits.op[op].relative+=s.timeout_kind==2;pw_cpu_waits.op[op].absolute+=s.timeout_kind==3;
    pw_cpu_waits.op[op].timeout+=status==0x102;
    pw_cpu_waits.op[op].success+=status>=0&&status<0x80;
    pw_cpu_waits.op[op].other+=!(status==0x102||(status>=0&&status<0x80));
    /* First and every 1024th call per operation, with an eight-sample total cap. */
    if(pw_cpu_waits.samples<8&&(pw_cpu_waits.op[op].calls-1)%1024==0) {
        unsigned n=pw_cpu_waits.samples++;
        pw_cpu_waits.sample[n].handle=s.handle;pw_cpu_waits.sample[n].caller=s.caller;
        pw_cpu_waits.sample[n].ticks=ticks;pw_cpu_waits.sample[n].timeout=s.timeout;
        pw_cpu_waits.sample[n].op=op;pw_cpu_waits.sample[n].count=s.count;
        pw_cpu_waits.sample[n].kind=s.timeout_kind;pw_cpu_waits.sample[n].status=status;
    }
}
static void pw_cpu_diag_flush(uint64_t now,unsigned tid)
{
    if(!pw_cpu_diag_enabled())return;
    pw_cpu_diag_lock_flush(now,tid);
    if(!pw_cpu_waits.since||now<pw_cpu_waits.since||now-pw_cpu_waits.since<5*pw_op_hz)return;
    for(unsigned i=0;i<PW_OP_COUNT;i++)if(pw_cpu_waits.op[i].calls) {
        fprintf(stderr,"PWWAITDIAG version=1 wine_tid=%04x native_tid=%d end_us=%llu window_us=%llu op=%s calls=%llu elapsed_us=%llu zero=%llu relative=%llu absolute=%llu infinite=%llu timeout=%llu success=%llu other=%llu\n",
            tid,pthread_getthreadid_np(),(unsigned long long)sceKernelGetProcessTime(),(unsigned long long)pw_op_us(now-pw_cpu_waits.since),pw_op_names[i],
            (unsigned long long)pw_cpu_waits.op[i].calls,(unsigned long long)pw_op_us(pw_cpu_waits.op[i].ticks),
            (unsigned long long)pw_cpu_waits.op[i].zero,(unsigned long long)pw_cpu_waits.op[i].relative,(unsigned long long)pw_cpu_waits.op[i].absolute,
            (unsigned long long)pw_cpu_waits.op[i].infinite,(unsigned long long)pw_cpu_waits.op[i].timeout,(unsigned long long)pw_cpu_waits.op[i].success,(unsigned long long)pw_cpu_waits.op[i].other);
    }
    for(unsigned i=0;i<pw_cpu_waits.samples;i++)fprintf(stderr,"PWWAITSAMPLE version=1 wine_tid=%04x native_tid=%d end_us=%llu op=%s handle=%#llx count=%u timeout_kind=%u timeout_100ns=%lld status=%#x elapsed_us=%llu unix_caller=%#llx\n",
        tid,pthread_getthreadid_np(),(unsigned long long)sceKernelGetProcessTime(),pw_op_names[pw_cpu_waits.sample[i].op],
        (unsigned long long)pw_cpu_waits.sample[i].handle,pw_cpu_waits.sample[i].count,pw_cpu_waits.sample[i].kind,
        (long long)pw_cpu_waits.sample[i].timeout,(unsigned)pw_cpu_waits.sample[i].status,
        (unsigned long long)pw_op_us(pw_cpu_waits.sample[i].ticks),(unsigned long long)pw_cpu_waits.sample[i].caller);
    memset(pw_cpu_waits.op,0,sizeof(pw_cpu_waits.op));pw_cpu_waits.samples=0;pw_cpu_waits.since=now;
}
