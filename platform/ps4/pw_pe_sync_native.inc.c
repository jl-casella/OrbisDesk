/* SPDX-License-Identifier: LGPL-2.1-or-later */
/* Included at the end of the Unix sync unit. The leaf runs with guest FS:
 * no TLS, libc, pthread, allocation, clock, logging or kernel call is allowed.
 * It borrows the existing refcounted cache and only changes unqueued objects.
 * Last cache references are closed later through the normal host-FS boundary. */
static __thread struct pw_pe_sync_context pw_pe_context;
static struct inproc_sync *pw_pe_cache_get(uint64_t handle,struct pw_pe_sync_request *request);
static void pw_pe_cache_put(struct inproc_sync *cache,struct pw_pe_sync_request *request)
{
    int id=cache->fd;
    if(__atomic_sub_fetch(&cache->refcount,1,__ATOMIC_RELEASE)==0)
        request->cleanup[request->cleanup_count++]=(uint32_t)id;
}
static struct inproc_sync *pw_pe_cache_get(uint64_t handle,struct pw_pe_sync_request *request)
{
    unsigned entry,index=inproc_sync_handle_to_index((HANDLE)(uintptr_t)handle,&entry);
    struct inproc_sync *block,*cache;
    if(entry>=INPROC_SYNC_CACHE_ENTRIES)return NULL;
    block=__atomic_load_n(&inproc_sync_cache[entry],__ATOMIC_ACQUIRE);
    if(!block)return NULL;
    cache=&block[index];
    LONG count=__atomic_load_n(&cache->refcount,__ATOMIC_ACQUIRE);
    while(count>0&&count<0x7fffffff) {
        if(__atomic_compare_exchange_n(&cache->refcount,&count,count+1,0,__ATOMIC_ACQUIRE,__ATOMIC_RELAXED)) {
            if(!__atomic_load_n(&cache->closed,__ATOMIC_ACQUIRE))return cache;
            pw_pe_cache_put(cache,request);return NULL;
        }
    }
    return NULL;
}
static int pw_pe_sync_leaf(struct pw_pe_sync_context *context,struct pw_pe_sync_request *request)
{
    struct inproc_sync *cache[PW_SYNC_MAX];struct pw_obj *objects[PW_SYNC_MAX];
    unsigned held=0,handled=0,gate_held=0;uint64_t expected=0;
    request->cleanup_count=0;request->deferred=0;request->status=0xc0000002u;
    if(context->magic!=PW_SYNC_MAGIC||context->abi!=PW_SYNC_ABI||context->flags!=7||pw_sync_flags!=7||inproc_device_fd<0)return 0;
    context->calls++;
    if(!context->cookie||!__atomic_compare_exchange_n(&pw_sync_guard,&expected,context->cookie,0,__ATOMIC_ACQUIRE,__ATOMIC_RELAXED)) {
        context->fallbacks++;return 0;
    }
    /* Guest FS leaf: no TLS or host helpers. Match native lock ordering:
     * owner word first, then lifetime gate. Never wait for an active stripe.
     * A miss releases the owner and uses the regular Wine path. This preserves
     * multi-object atomicity and excludes close/queue/table mutation while PE
     * borrows cache entries. PE does not bypass the stripes' lifetime gate. */
    if(pw_parallel_settings&PW_PARALLEL_OBJECTS) {
        unsigned empty=0;
        if(!__atomic_compare_exchange_n(&pw_parallel_gate,&empty,PW_PAR_WRITER,0,__ATOMIC_ACQUIRE,__ATOMIC_RELAXED))goto done;
        gate_held=1;
    }
    unsigned count=request->op==PW_PE_WAIT?request->count:1;
    if(!count||count>PW_SYNC_MAX||!request->owner)goto done;
    for(unsigned i=0;i<count;i++) {
        struct inproc_sync *c=pw_pe_cache_get(request->handles[i],request);
        if(!c)goto done;
        cache[held++]=c;
        struct pw_obj *o=pw_get(c->fd);
        unsigned access=request->op==PW_PE_WAIT?SYNCHRONIZE:request->op==PW_PE_MUTEX_RELEASE?MUTANT_QUERY_STATE:
            request->op==PW_PE_SEM_RELEASE?SEMAPHORE_MODIFY_STATE:EVENT_MODIFY_STATE;
        if(!o||(c->access&access)!=access||o->server_waiters||o->waiters.next!=&o->waiters||o->ownerdead)goto done;
        if(o->type!=PW_EVENT&&o->type!=PW_MUTEX&&o->type!=PW_SEM)goto done;
        objects[i]=o;
    }
    if(request->op==PW_PE_WAIT) {
        unsigned chosen=count;
        for(unsigned i=0;i<count;i++) {
            if(request->all) {
                if(!pw_acquirable(objects[i],request->owner)||objects[i]->count==UINT32_MAX)goto done;
                for(unsigned j=0;j<i;j++)if(objects[j]==objects[i])goto done;
            } else if(chosen==count&&pw_acquirable(objects[i],request->owner)&&objects[i]->count!=UINT32_MAX)chosen=i;
        }
        if(request->all) {
            for(unsigned i=0;i<count;i++)pw_acquire(objects[i],request->owner);
            request->status=0;
        } else {
            if(chosen==count)goto done;
            pw_acquire(objects[chosen],request->owner);request->status=chosen;
        }
        pw_stats.waits++;pw_stats.fast_waits++;handled=1;
    } else {
        struct pw_obj *o=objects[0];
        switch(request->op) {
        case PW_PE_EVENT_SET:
        case PW_PE_EVENT_RESET:
            if(o->type!=PW_EVENT)goto done;
            o->signaled=request->op==PW_PE_EVENT_SET;break;
        case PW_PE_MUTEX_RELEASE:
            if(o->type!=PW_MUTEX||!o->count||o->owner!=request->owner)goto done;
            if(!--o->count)o->owner=0;break;
        case PW_PE_SEM_RELEASE:
            if(o->type!=PW_SEM||!request->argument||request->argument>o->max-o->count)goto done;
            o->count+=request->argument;break;
        default:goto done;
        }
        handled=1;request->status=0;
    }
done:
    while(held)pw_pe_cache_put(cache[--held],request);
    if(gate_held)__atomic_store_n(&pw_parallel_gate,0,__ATOMIC_RELEASE);
    request->deferred=__atomic_exchange_n(&pw_sync_guard,0,__ATOMIC_RELEASE)&3;
    context->hits+=handled;context->fallbacks+=!handled;
    return handled;
}
void *pw_sync_pe_context(void)
{
    if(pw_sync_flags!=7)return NULL;
    if(!pw_pe_context.magic) {
        extern int pthread_getthreadid_np(void);
        pw_pe_context.abi=PW_SYNC_ABI;pw_pe_context.size=sizeof(pw_pe_context);pw_pe_context.flags=pw_sync_flags;
        pw_pe_context.cookie=pw_sync_cookie();pw_pe_context.native_tid=pthread_getthreadid_np();
        pw_pe_context.leaf=(uint64_t)(uintptr_t)pw_pe_sync_leaf;
        pw_pe_context.magic=PW_SYNC_MAGIC;
    }
    return &pw_pe_context;
}
int pw_sync_pe_cleanup(struct pw_pe_sync_request *request)
{
    if(request->cleanup_count>PW_SYNC_MAX||(request->deferred&~UINT64_C(3)))return 0;
    for(unsigned i=0;i<request->cleanup_count;i++)pw_ntsync_close((int)request->cleanup[i]);
    pw_pe_context.cleanups+=request->cleanup_count;request->cleanup_count=0;
    unsigned deferred=(unsigned)request->deferred;request->deferred=0;pw_sync_redeliver(deferred);return 1;
}
void pw_sync_pe_report(unsigned tid)
{
    if(!pw_pe_context.magic)return;
    fprintf(stderr,"PWPEFAST version=1 wine_tid=%04x native_tid=%llu calls=%llu hits=%llu fallbacks=%llu cleanups=%llu scope=nonalertable_infinite_ready_waits,null_output_updates,unqueued_objects\n",
        tid,(unsigned long long)pw_pe_context.native_tid,(unsigned long long)pw_pe_context.calls,
        (unsigned long long)pw_pe_context.hits,(unsigned long long)pw_pe_context.fallbacks,(unsigned long long)pw_pe_context.cleanups);
}
