/* SPDX-License-Identifier: LGPL-2.1-or-later */
/* Included after pw_acquire. Unqueued client operations only. The shared gate
 * pins the table and object lifetime; sorted try-only stripes protect state.
 * All queues, wait-all, server watches, close/dup/exit retain exclusive access. */
static int pw_parallel_eligible(const struct pw_obj *obj)
{return obj&&!obj->server_waiters&&obj->waiters.next==&obj->waiters&&!obj->ownerdead;}
static int pw_parallel_wait(struct ntsync_wait_args *args,int *result)
{
    if(!(pw_parallel_settings&PW_PARALLEL_OBJECTS)||args->count!=1||!args->objs)return 0;
    const int *ids=(const int *)(uintptr_t)args->objs;unsigned first,second;int handled=0;
    if(!pw_parallel_read_try((unsigned)ids[0],args->alert?args->alert:(unsigned)ids[0],&first,&second))return 0;
    struct pw_obj *obj=pw_get(ids[0]),*alert=args->alert?pw_get((int)args->alert):NULL;
    if(!pw_parallel_eligible(obj)||(args->alert&&!pw_parallel_eligible(alert)))goto done;
    if(obj->count==UINT32_MAX||(alert&&alert->count==UINT32_MAX))goto done;
    if(pw_acquirable(obj,args->owner)){pw_acquire(obj,args->owner);args->index=0;handled=1;}
    else if(alert&&pw_acquirable(alert,args->owner)){pw_acquire(alert,args->owner);args->index=1;handled=1;}
    if(handled){__atomic_add_fetch(&pw_stats.waits,1,__ATOMIC_RELAXED);__atomic_add_fetch(&pw_stats.fast_waits,1,__ATOMIC_RELAXED);*result=0;}
done:
    pw_parallel_read_leave(first,second,handled);return handled;
}
static int pw_parallel_ioctl(int id,unsigned long request,void *arg,int *result)
{
    unsigned first,second;int handled=0,error=0;
    if(!(pw_parallel_settings&PW_PARALLEL_OBJECTS))return 0;
    if(request!=NTSYNC_IOC_SEM_RELEASE&&request!=NTSYNC_IOC_SEM_READ&&request!=NTSYNC_IOC_MUTEX_UNLOCK&&request!=NTSYNC_IOC_MUTEX_READ&&request!=NTSYNC_IOC_EVENT_SET&&request!=NTSYNC_IOC_EVENT_RESET&&request!=NTSYNC_IOC_EVENT_READ)return 0;
    if(!pw_parallel_read_try((unsigned)id,(unsigned)id,&first,&second))return 0;
    struct pw_obj *obj=pw_get(id);if(!pw_parallel_eligible(obj))goto done;
    handled=1;
    switch(request){
    case NTSYNC_IOC_SEM_RELEASE:{__u32 *count=arg,prev=obj->count;if(obj->type!=PW_SEM){error=EINVAL;break;}if(*count>obj->max-obj->count){error=EOVERFLOW;break;}obj->count+=*count;*count=prev;break;}
    case NTSYNC_IOC_SEM_READ:{struct ntsync_sem_args *a=arg;if(obj->type!=PW_SEM){error=EINVAL;break;}a->count=obj->count;a->max=obj->max;break;}
    case NTSYNC_IOC_MUTEX_UNLOCK:{struct ntsync_mutex_args *a=arg;if(obj->type!=PW_MUTEX||!a->owner){error=EINVAL;break;}if(!obj->count||obj->owner!=a->owner){error=EPERM;break;}a->count=obj->count;if(!--obj->count)obj->owner=0;break;}
    case NTSYNC_IOC_MUTEX_READ:{struct ntsync_mutex_args *a=arg;if(obj->type!=PW_MUTEX){error=EINVAL;break;}a->count=obj->count;a->owner=obj->owner;break;}
    case NTSYNC_IOC_EVENT_SET:case NTSYNC_IOC_EVENT_RESET:{__u32 *prev=arg;if(obj->type!=PW_EVENT){error=EINVAL;break;}if(prev)*prev=obj->signaled;obj->signaled=request==NTSYNC_IOC_EVENT_SET;break;}
    case NTSYNC_IOC_EVENT_READ:{struct ntsync_event_args *a=arg;if(obj->type!=PW_EVENT){error=EINVAL;break;}a->manual=obj->manual;a->signaled=obj->signaled;break;}
    }
done:
    pw_parallel_read_leave(first,second,handled);if(handled){*result=error?-1:0;if(error)errno=error;}return handled;
}
