/* SPDX-License-Identifier: LGPL-2.1-or-later */
/* wow64.dll PE64: keep unsupported calls on the original Wine path. Slot 17
 * is in Wine's reserved WoW64 TLS range (0..18), not application TLS. */
#include "pw_sync_perf.h"
#define PW_SYNC_TLS_SLOT 17
static LONG pw_pe_setting;
static BOOL pw_pe_sync_enabled(void)
{
    LONG checked=__atomic_load_n(&pw_pe_setting,__ATOMIC_ACQUIRE);
    if(!checked) {
        LONG expected=0;
        if(__atomic_compare_exchange_n(&pw_pe_setting,&expected,-1,0,__ATOMIC_ACQ_REL,__ATOMIC_ACQUIRE)) {
            UNICODE_STRING key,value;WCHAR buffer[8];
            RtlInitUnicodeString(&key,L"PW_CPU_SYNC_FLAGS");
            value.Buffer=buffer;value.Length=0;value.MaximumLength=sizeof(buffer);
            BOOL enabled=!RtlQueryEnvironmentVariable_U(NULL,&key,&value)&&value.Length==sizeof(WCHAR)&&buffer[0]=='7';
            __atomic_store_n(&pw_pe_setting,enabled?8:1,__ATOMIC_RELEASE);return enabled;
        }
        return FALSE;
    }
    return checked==8;
}
static struct pw_pe_sync_context *pw_pe_sync_get(void)
{
    if(!pw_pe_sync_enabled())return NULL;
    struct pw_pe_sync_context *context=NtCurrentTeb()->TlsSlots[PW_SYNC_TLS_SLOT];
    if(context==(void *)1)return NULL;
    if(!context) {
        if(NtQueryInformationThread((HANDLE)(LONG_PTR)-2,(THREADINFOCLASS)PW_SYNC_INFO_CLASS,&context,sizeof(context),NULL)||!context)
            context=(void *)1;
        NtCurrentTeb()->TlsSlots[PW_SYNC_TLS_SLOT]=context;
    }
    return context==(void *)1?NULL:context;
}
static BOOL pw_pe_sync_try(unsigned op,unsigned count,const HANDLE *handles,unsigned all,unsigned argument,NTSTATUS *status)
{
    struct pw_pe_sync_context *context=pw_pe_sync_get();
    if(!context||context->magic!=PW_SYNC_MAGIC||context->abi!=PW_SYNC_ABI||context->size!=sizeof(*context)||context->flags!=7||!context->leaf||count>PW_SYNC_MAX)return FALSE;
    struct pw_pe_sync_request request;
    request.op=op;request.count=count;request.all=all;request.owner=HandleToULong(NtCurrentTeb()->ClientId.UniqueThread);
    request.argument=argument;
    for(unsigned i=0;i<count;i++)request.handles[i]=(uint64_t)(ULONG_PTR)handles[i];
    typedef int (__attribute__((sysv_abi)) *leaf_type)(struct pw_pe_sync_context *,struct pw_pe_sync_request *);
    int handled=((leaf_type)(ULONG_PTR)context->leaf)(context,&request);
    if(request.cleanup_count||request.deferred) {
        NTSTATUS cleanup=NtQueryInformationThread((HANDLE)(LONG_PTR)-2,(THREADINFOCLASS)PW_SYNC_CLEAN_CLASS,&request,sizeof(request),NULL);
        if(cleanup)RtlRaiseStatus(cleanup); /* a completed operation is never silently repeated */
    }
    if(handled)*status=(NTSTATUS)request.status;
    return handled;
}
