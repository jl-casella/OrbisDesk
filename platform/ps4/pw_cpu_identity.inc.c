/* SPDX-License-Identifier: LGPL-2.1-or-later */
/* Wine Unix ABI only. Bounded queries on the reporting thread, with host FS active. */
#include <errno.h>
static unsigned pw_cpu_identity_events;
static int pw_cpu_identity_token(void)
{
    return __atomic_fetch_add(&pw_cpu_identity_events,1,__ATOMIC_RELAXED)<512;
}
static void pw_cpu_identity_string(char *out,size_t capacity,const UNICODE_STRING *s)
{
    size_t n=s->Length/sizeof(WCHAR);if(n>=capacity)n=capacity-1;
    if(!s->Buffer)n=0;
    for(size_t i=0;i<n;i++) {
        unsigned c=s->Buffer[i];
        out[i]=(c>=33&&c<=126&&c!='='&&c!='"')?(char)c:'_';
    }
    out[n]=0;
}
static void pw_cpu_diag_identity(unsigned tid)
{
    static __thread int recorded;
    if(recorded>=3||!pw_cpu_diag_enabled())return;
    recorded++;
    if(!pw_cpu_identity_token())return;
    void *entry=NULL;SIZE_T received=0;
    union {void *align;unsigned char bytes[1024];} module={0},name={0};
    char module_text[384]="unknown",name_text[96]="unknown";
    NTSTATUS start_status=NtQueryInformationThread((HANDLE)(LONG_PTR)-2,ThreadQuerySetWin32StartAddress,&entry,sizeof(entry),NULL);
    NTSTATUS module_status=entry?NtQueryVirtualMemory((HANDLE)(LONG_PTR)-1,entry,MemoryMappedFilenameInformation,module.bytes,sizeof(module.bytes),&received):(NTSTATUS)0xc000000d;
    if(!module_status)pw_cpu_identity_string(module_text,sizeof(module_text),(UNICODE_STRING *)module.bytes);
    NTSTATUS name_status=NtQueryInformationThread((HANDLE)(LONG_PTR)-2,ThreadNameInformation,name.bytes,sizeof(name.bytes),NULL);
    if(!name_status)pw_cpu_identity_string(name_text,sizeof(name_text),(UNICODE_STRING *)name.bytes);
    if(!start_status&&!name_status&&name_text[0])recorded=3;
    fprintf(stderr,"PWTIDENT version=1 kind=self wine_tid=%04x native_tid=%d entry=%p module=%s name=%s sanitized=1 start_status=%#x module_status=%#x name_status=%#x\n",
        tid,pthread_getthreadid_np(),entry,module_text[0]?module_text:"unnamed",name_text[0]?name_text:"unnamed",(unsigned)start_status,(unsigned)module_status,(unsigned)name_status);
}
static void pw_cpu_diag_created(HANDLE handle,void *entry)
{
    if(!pw_cpu_diag_enabled()||!pw_cpu_identity_token())return;
    int saved_errno=errno;
    THREAD_BASIC_INFORMATION tbi={0};
    NTSTATUS status=NtQueryInformationThread(handle,ThreadBasicInformation,&tbi,sizeof(tbi),NULL);
    fprintf(stderr,"PWTIDENT version=1 kind=create parent_native_tid=%d wine_tid=%04x entry=%p query_status=%#x\n",
        pthread_getthreadid_np(),(unsigned)(ULONG_PTR)tbi.ClientId.UniqueThread,entry,(unsigned)status);
    errno=saved_errno;
}
static void pw_cpu_diag_named(HANDLE handle,const void *data,ULONG length)
{
    if(!pw_cpu_diag_enabled()||length!=sizeof(THREAD_NAME_INFORMATION)||!data||!pw_cpu_identity_token())return;
    int saved_errno=errno;
    const THREAD_NAME_INFORMATION *info=data;char name[96];THREAD_BASIC_INFORMATION tbi={0};
    NTSTATUS status=NtQueryInformationThread(handle,ThreadBasicInformation,&tbi,sizeof(tbi),NULL);
    pw_cpu_identity_string(name,sizeof(name),&info->ThreadName);
    fprintf(stderr,"PWTIDENT version=1 kind=name native_tid=%d wine_tid=%04x name=%s sanitized=1 query_status=%#x\n",
        pthread_getthreadid_np(),(unsigned)(ULONG_PTR)tbi.ClientId.UniqueThread,name[0]?name:"unnamed",(unsigned)status);
    errno=saved_errno;
}
