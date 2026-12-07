/* SPDX-License-Identifier: LGPL-2.1-or-later */
/* Explorer's independent registry worker. The existing kernelbase closer may
 * also poll: native render_taken admits exactly one consumer per request. */
static int orbis_overlay_render_read(const WCHAR *exe,LSTATUS *status)
{
    WCHAR key[160],value[32];DWORD size=sizeof(value);int choice=0;
    swprintf(key,ARRAY_SIZE(key),L"Software\\Wine\\AppDefaults\\%s\\Direct3D",exe);
    *status=RegGetValueW(HKEY_CURRENT_USER,key,L"renderer",RRF_RT_REG_SZ,NULL,value,&size);
    if(*status && *status!=ERROR_FILE_NOT_FOUND) return -1;
    if(!*status && !wcsicmp(value,L"gl")) choice|=1;
    else if(!*status && wcsicmp(value,L"vulkan")) choice=-1;
    swprintf(key,ARRAY_SIZE(key),L"Software\\Wine\\AppDefaults\\%s\\DllOverrides",exe);size=sizeof(value);
    *status=RegGetValueW(HKEY_CURRENT_USER,key,L"d3d9",RRF_RT_REG_SZ,NULL,value,&size);
    if(*status==ERROR_FILE_NOT_FOUND) *status=0;
    else if(*status) return -1;
    else if(value[0]=='b' || value[0]=='B') {if(choice>=0) choice|=2;}
    else if(value[0]!='n' && value[0]!='N') choice=-1;
    return choice;
}
static LSTATUS orbis_overlay_render_write(const WCHAR *exe,int choice)
{
    static const WCHAR *const dlls[]={L"d3d8",L"d3d9"};
    WCHAR key[160];LSTATUS status;
    swprintf(key,ARRAY_SIZE(key),L"Software\\Wine\\AppDefaults\\%s\\Direct3D",exe);
    if(choice&1) status=RegSetKeyValueW(HKEY_CURRENT_USER,key,L"renderer",REG_SZ,L"gl",sizeof(L"gl"));
    else if((status=RegDeleteKeyValueW(HKEY_CURRENT_USER,key,L"renderer"))==ERROR_FILE_NOT_FOUND) status=0;
    if(status) return status;
    swprintf(key,ARRAY_SIZE(key),L"Software\\Wine\\AppDefaults\\%s\\DllOverrides",exe);
    for(unsigned i=0;i<ARRAY_SIZE(dlls) && !status;i++) {
        if(choice&2) status=RegSetKeyValueW(HKEY_CURRENT_USER,key,dlls[i],REG_SZ,L"builtin",sizeof(L"builtin"));
        else if((status=RegDeleteKeyValueW(HKEY_CURRENT_USER,key,dlls[i]))==ERROR_FILE_NOT_FOUND) status=0;
    }
    return status;
}
/* OrbisDesk's trace switch (PW_TRACE=0|1, platform/ps4/pw_trace.h); unset counts as on. Read once. */
static BOOL orbis_registry_traced(void)
{
    static LONG traced=-1;
    if(traced<0) {
        WCHAR value[4];
        traced=!(GetEnvironmentVariableW(L"PW_TRACE",value,ARRAY_SIZE(value))==1 && value[0]=='0');
    }
    return traced;
}
/* SHARE SETTINGS (native/hw_overlay.c): the execution mode winecfg keeps for an EXE name, read as winecfg reads it
 * (native/winecfg_execution.h): a per-path profile whose ExecutablePath ends in that name, then AppDefaults'
 * OrbisExecutionMode, then the older OrbisRunsAlone. Two paths with that name and different modes give "-". */
static int orbis_share_mode_index(const WCHAR *value)
{
    static const WCHAR *const names[]={L"auto",L"guest",L"separate",L"exclusive",L"translator"};
    for(unsigned i=0;i<ARRAY_SIZE(names);i++) if(!wcsicmp(value,names[i])) return (int)i;
    return 0;  /* pw_execution_parse: anything else is auto */
}
static const char *orbis_overlay_share_mode(const WCHAR *exe)
{
    static const char *const names[]={"auto","guest","separate","exclusive","translator"};
    WCHAR name[64],path[MAX_PATH],value[16],key[160];
    HKEY root,sub;
    DWORD size;
    int found=-1,conflict=0;
    if(!RegOpenKeyExW(HKEY_CURRENT_USER,L"Software\\OrbisDesk\\Execution",0,KEY_READ,&root)) {
        for(DWORD index=0;;index++) {
            size=ARRAY_SIZE(name);
            if(RegEnumKeyExW(root,index,name,&size,NULL,NULL,NULL,NULL)) break;
            if(RegOpenKeyExW(root,name,0,KEY_READ,&sub)) continue;
            size=sizeof(path);
            if(!RegGetValueW(sub,NULL,L"ExecutablePath",RRF_RT_REG_SZ,NULL,path,&size)) {
                const WCHAR *base=path;
                for(const WCHAR *at=path;*at;at++) if(*at=='\\' || *at=='/') base=at+1;
                size=sizeof(value);
                if(!wcsicmp(base,exe) && !RegGetValueW(sub,NULL,L"Mode",RRF_RT_REG_SZ,NULL,value,&size)) {
                    int mode=orbis_share_mode_index(value);
                    if(found>=0 && found!=mode) conflict=1;
                    found=mode;
                }
            }
            RegCloseKey(sub);
        }
        RegCloseKey(root);
    }
    if(conflict) return "-";
    if(found>=0) return names[found];
    swprintf(key,ARRAY_SIZE(key),L"Software\\Wine\\AppDefaults\\%s",exe);
    size=sizeof(value);
    if(!RegGetValueW(HKEY_CURRENT_USER,key,L"OrbisExecutionMode",RRF_RT_REG_SZ,NULL,value,&size))
        return names[orbis_share_mode_index(value)];
    size=sizeof(value);
    if(!wcsicmp(exe,L"d3d11test64.exe") || !wcsicmp(exe,L"d3d11tests64.exe")) return "auto";  /* retired seeds */
    if(!RegGetValueW(HKEY_CURRENT_USER,key,L"OrbisRunsAlone",RRF_RT_REG_SZ,NULL,value,&size) && (value[0]=='Y' || value[0]=='y'))
        return "exclusive";
    return "auto";
}
/* AppDefaults\<exe>\DllOverrides as "name:order|...", raw; d3d8 and d3d9 are RENDERER's and stay out. The native
 * side (native/hw_share.h pw_share_dlls) normalizes and keeps only valid names and Wine's load orders. */
static void orbis_overlay_share_dlls(const WCHAR *exe,char *out,size_t size)
{
    WCHAR key[160],name[64],data[64];
    HKEY dlls;
    size_t at=0;
    out[0]=0;
    swprintf(key,ARRAY_SIZE(key),L"Software\\Wine\\AppDefaults\\%s\\DllOverrides",exe);
    if(RegOpenKeyExW(HKEY_CURRENT_USER,key,0,KEY_READ,&dlls)) return;
    for(DWORD index=0;;index++) {
        DWORD name_size=ARRAY_SIZE(name),data_size=sizeof(data)-sizeof(WCHAR),type=0;
        char name8[64],data8[64];
        LSTATUS status;
        memset(data,0,sizeof(data));
        status=RegEnumValueW(dlls,index,name,&name_size,NULL,&type,(BYTE *)data,&data_size);
        if(status==ERROR_NO_MORE_ITEMS) break;
        if(status || type!=REG_SZ || !wcsicmp(name,L"d3d8") || !wcsicmp(name,L"d3d9")) continue;
        if(!WideCharToMultiByte(CP_UTF8,0,name,-1,name8,sizeof(name8),NULL,NULL) ||
           !WideCharToMultiByte(CP_UTF8,0,data,-1,data8,sizeof(data8),NULL,NULL)) continue;
        int written=snprintf(out+at,size-at,"%s%s:%s",at?"|":"",name8,data8);
        if(written<0 || (size_t)written>=size-at) {out[at]=0;break;}
        at+=(size_t)written;
    }
    RegCloseKey(dlls);
}
/* "<overlay-share-poll>": "get <exe>" or "-"; answered "<status> <mode> <renderer choice> <exe>\t<dlls>", at most
 * the native call's 260 bytes */
static void orbis_overlay_share_poll(void)
{
    char request[160],result[260],dlls[150],ignore[8];
    const char *name,*mode="-";
    WCHAR exe[64];
    LSTATUS status=0;
    int choice=-1;
    if(!orbis_native_call("<overlay-share-poll>",request,sizeof(request)) || strncmp(request,"get ",4)) return;
    name=request+4;dlls[0]=0;
    if(!MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,name,-1,exe,ARRAY_SIZE(exe)) || !exe[0] || wcspbrk(exe,L"\\/"))
        status=ERROR_INVALID_NAME;
    else {
        LSTATUS render_status;
        choice=orbis_overlay_render_read(exe,&render_status);
        if(render_status) choice=-1;  /* the renderer unread; the mode and DLLs still go */
        mode=orbis_overlay_share_mode(exe);
        orbis_overlay_share_dlls(exe,dlls,sizeof(dlls));
    }
    if(status || orbis_registry_traced())
        ERR("PWOVERLAY registry worker share exe=%s mode=%s choice=%d dlls=%u status=%ld\n",debugstr_a(name),mode,choice,
            (unsigned)strlen(dlls),status);
    snprintf(result,sizeof(result),"<overlay-share-result>%ld %s %c %s\t%s",status,mode,choice<0?'-':'0'+choice,name,dlls);
    orbis_native_call(result,ignore,sizeof(ignore));
}
static void orbis_overlay_registry_poll(void)
{
    char request[160],result[200],ignore[8];const char *name=NULL;
    WCHAR exe[64];LSTATUS status=0;int choice=-1,set=0;
    if(!orbis_native_call("<overlay-render-poll>",request,sizeof(request))) return;
    if(!strncmp(request,"get ",4)) name=request+4;
    else if(!strncmp(request,"set ",4) && request[4]>='0' && request[4]<='3' && request[5]==' ') {
        name=request+6;set=1;choice=request[4]-'0';
    }
    if(!name) return;
    if(!MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,name,-1,exe,ARRAY_SIZE(exe)) || !exe[0] || wcspbrk(exe,L"\\/")) {
        status=ERROR_INVALID_NAME;choice=-1;
    } else if(!set || !(status=orbis_overlay_render_write(exe,choice))) choice=orbis_overlay_render_read(exe,&status);
    else choice=-1;
    if(set || status || orbis_registry_traced())
        ERR("PWOVERLAY registry worker %s exe=%s choice=%d status=%ld\n",set?"set":"get",debugstr_a(name),choice,status);
    snprintf(result,sizeof(result),"<overlay-render-result>%s %c %ld %s",set?"set":"get",choice<0?'-':'0'+choice,status,name);
    orbis_native_call(result,ignore,sizeof(ignore));
}
static DWORD WINAPI orbis_overlay_registry_worker(void *unused)
{
    (void)unused;
    if(orbis_registry_traced()) ERR("PWOVERLAY registry worker ready startup=desktop poll_ms=150\n");
    for(;;) {orbis_overlay_registry_poll();orbis_overlay_share_poll();Sleep(150);}
    return 0;
}
void orbis_overlay_registry_start(void);
void orbis_overlay_registry_start(void)
{
    static LONG started;HANDLE thread;
    if(InterlockedCompareExchange(&started,1,0)) return;
    thread=CreateThread(NULL,0,orbis_overlay_registry_worker,NULL,0,NULL);
    if(thread) CloseHandle(thread);
    else {InterlockedExchange(&started,0);ERR("PWOVERLAY registry worker start failed error=%lu\n",GetLastError());}
}
