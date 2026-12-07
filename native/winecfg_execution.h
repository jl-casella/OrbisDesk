/* SPDX-License-Identifier: LGPL-2.1-or-later */
#include "winnls.h"
#include "pw_execution_mode.h"
#define IDC_ORBIS_EXECUTION 1290
#define IDC_ORBIS_EXECUTION_HELP 1291
#define IDC_ORBIS_DLL_OVERRIDES 1292
#define IDC_ORBIS_DLL_HELP 1293
#define IDC_ORBIS_DLL_PRESET 1294
static const WCHAR *orbis_execution_target;
static WCHAR *orbis_added[64];
static unsigned int orbis_added_count;
static int orbis_execution_selection;
static char orbis_dll_preset_values[16][512];
static char orbis_dll_preset_labels[16][48];
static unsigned int orbis_dll_preset_count;
static BOOL orbis_path_target(void);
static BOOL orbis_pe_matches_target(const WCHAR *path);
static void orbis_update_dll_overrides(HWND dialog);

/* Inspect a PE import table without loading the game DLL. The map and every RVA are bounds-checked because these
 * files can come from imported games. The mask avoids reopening the same DLL for each preset choice. */
static const char *orbis_preset_imports[]={"d3d8","d3d9","dxgi","d3d10","d3d10core","d3d11","d3d12","d3d12core",
    "ddraw","opengl32","dinput","dinput8","xinput1_1","xinput1_2","xinput1_3","xinput1_4","xinput9_1_0","dsound",
    "xaudio2_0","xaudio2_1","xaudio2_2","xaudio2_3","xaudio2_4","xaudio2_5","xaudio2_6","xaudio2_7",
    "xaudio2_8","xaudio2_9"};
static DWORD orbis_pe_import_mask(const WCHAR *path)
{
    HANDLE file=INVALID_HANDLE_VALUE,mapping=NULL;const BYTE *data=NULL;LARGE_INTEGER length;DWORD mask=0;
    DWORD pe_offset;const IMAGE_FILE_HEADER *coff;const BYTE *optional;WORD optional_size,magic;DWORD import_rva;
    const IMAGE_SECTION_HEADER *sections;WORD section_count;
    file=CreateFileW(path,GENERIC_READ,FILE_SHARE_READ|FILE_SHARE_WRITE|FILE_SHARE_DELETE,NULL,OPEN_EXISTING,FILE_ATTRIBUTE_NORMAL,NULL);
    if(file==INVALID_HANDLE_VALUE||!GetFileSizeEx(file,&length)||length.QuadPart<(LONGLONG)sizeof(IMAGE_DOS_HEADER)||length.QuadPart>0x10000000)goto done;
    mapping=CreateFileMappingW(file,NULL,PAGE_READONLY,0,0,NULL);if(!mapping)goto done;
    data=MapViewOfFile(mapping,FILE_MAP_READ,0,0,0);if(!data)goto done;
    const IMAGE_DOS_HEADER *dos=(const IMAGE_DOS_HEADER *)data;
    if(dos->e_magic!=IMAGE_DOS_SIGNATURE||dos->e_lfanew<0||(ULONGLONG)dos->e_lfanew+24>(ULONGLONG)length.QuadPart)goto done;
    pe_offset=(DWORD)dos->e_lfanew;
    if(*(const DWORD *)(data+pe_offset)!=IMAGE_NT_SIGNATURE)goto done;
    coff=(const IMAGE_FILE_HEADER *)(data+pe_offset+4);optional=data+pe_offset+24;optional_size=coff->SizeOfOptionalHeader;
    if((ULONGLONG)pe_offset+24+optional_size>(ULONGLONG)length.QuadPart||optional_size<2)goto done;
    magic=*(const WORD *)optional;
    if(magic==IMAGE_NT_OPTIONAL_HDR32_MAGIC){if(optional_size<96+8+8||*(const DWORD *)(optional+92)<=1)goto done;import_rva=*(const DWORD *)(optional+96+8);}
    else if(magic==IMAGE_NT_OPTIONAL_HDR64_MAGIC){if(optional_size<112+8+8||*(const DWORD *)(optional+108)<=1)goto done;import_rva=*(const DWORD *)(optional+112+8);}
    else goto done;
    section_count=coff->NumberOfSections;
    if(!import_rva||!section_count||section_count>96)goto done;
    sections=(const IMAGE_SECTION_HEADER *)(optional+optional_size);
    const ULONGLONG table_size=(ULONGLONG)section_count*sizeof(*sections);
    const ULONGLONG section_file_offset=(ULONGLONG)pe_offset+24+optional_size;
    if(section_file_offset+table_size>(ULONGLONG)length.QuadPart)goto done;
    ULONGLONG table_offset=0;BOOL mapped=FALSE;
    for(WORD i=0;i<section_count;i++){
        const DWORD va=sections[i].VirtualAddress,raw=sections[i].PointerToRawData,raw_size=sections[i].SizeOfRawData;
        const DWORD span=sections[i].Misc.VirtualSize>raw_size?sections[i].Misc.VirtualSize:raw_size;
        if(import_rva>=va&&import_rva-va<span&&import_rva-va<raw_size&&(ULONGLONG)raw+(import_rva-va)<(ULONGLONG)length.QuadPart){table_offset=(ULONGLONG)raw+(import_rva-va);mapped=TRUE;break;}
    }
    if(!mapped)goto done;
    for(unsigned i=0;i<256;i++){
        const ULONGLONG at=table_offset+(ULONGLONG)i*sizeof(IMAGE_IMPORT_DESCRIPTOR);
        if(at+sizeof(IMAGE_IMPORT_DESCRIPTOR)>(ULONGLONG)length.QuadPart)break;
        const IMAGE_IMPORT_DESCRIPTOR *desc=(const IMAGE_IMPORT_DESCRIPTOR *)(data+at);
        if(!desc->Name)break;
        ULONGLONG name_offset=0;BOOL name_mapped=FALSE;
        for(WORD j=0;j<section_count;j++){
            const DWORD va=sections[j].VirtualAddress,raw=sections[j].PointerToRawData,raw_size=sections[j].SizeOfRawData;
            if(desc->Name>=va&&desc->Name-va<raw_size&&(ULONGLONG)raw+(desc->Name-va)<(ULONGLONG)length.QuadPart){name_offset=(ULONGLONG)raw+(desc->Name-va);name_mapped=TRUE;break;}
        }
        if(!name_mapped)continue;
        const char *name=(const char *)(data+name_offset);size_t max=(size_t)((ULONGLONG)length.QuadPart-name_offset),n=0;
        while(n<max&&n<260&&name[n])n++;
        if(!n||n>=260||n==max)continue;
        char imported[260];memcpy(imported,name,n);imported[n]=0;
        if(n>4&&!lstrcmpiA(imported+n-4,".dll"))imported[n-4]=0;
        for(unsigned k=0;k<ARRAY_SIZE(orbis_preset_imports);k++)if(!lstrcmpiA(imported,orbis_preset_imports[k]))mask|=1u<<k;
    }
done:
    if(data)UnmapViewOfFile(data);if(mapping)CloseHandle(mapping);if(file!=INVALID_HANDLE_VALUE)CloseHandle(file);
    return mask;
}

static DWORD orbis_program_import_mask(void)
{
    static WCHAR cached_path[MAX_PATH];static DWORD cached_mask;static BOOL cached;
    WCHAR pattern[MAX_PATH],directory[MAX_PATH],path[MAX_PATH];WIN32_FIND_DATAW entry;HANDLE find;unsigned inspected=0;
    if(!orbis_path_target())return 0;
    if(cached&&!wcsicmp(cached_path,orbis_execution_target))return cached_mask;
    lstrcpynW(cached_path,orbis_execution_target,ARRAY_SIZE(cached_path));cached=TRUE;cached_mask=orbis_pe_import_mask(orbis_execution_target);
    lstrcpynW(directory,orbis_execution_target,ARRAY_SIZE(directory));
    WCHAR *slash=wcsrchr(directory,L'\\');if(!slash)return cached_mask;slash[1]=0;
    int pattern_size=swprintf(pattern,ARRAY_SIZE(pattern),L"%ls*.dll",directory);
    if(pattern_size<0||(size_t)pattern_size>=ARRAY_SIZE(pattern))return cached_mask;
    find=FindFirstFileW(pattern,&entry);if(find==INVALID_HANDLE_VALUE)return cached_mask;
    do{
        if(entry.dwFileAttributes&FILE_ATTRIBUTE_DIRECTORY)continue;
        if(++inspected>128)break;
        int written=swprintf(path,ARRAY_SIZE(path),L"%ls%ls",directory,entry.cFileName);
        if(written<0||(size_t)written>=ARRAY_SIZE(path))continue;
        if(!orbis_pe_matches_target(path))continue;
        WCHAR local_name[260];lstrcpynW(local_name,entry.cFileName,ARRAY_SIZE(local_name));
        WCHAR *extension=wcsrchr(local_name,L'.');if(extension&&!wcsicmp(extension,L".dll"))*extension=0;
        for(unsigned k=0;k<ARRAY_SIZE(orbis_preset_imports);k++){
            WCHAR known[40];
            if(MultiByteToWideChar(CP_UTF8,0,orbis_preset_imports[k],-1,known,ARRAY_SIZE(known))&&
               !wcsicmp(local_name,known))cached_mask|=1u<<k;
        }
        cached_mask|=orbis_pe_import_mask(path);
    }while(FindNextFileW(find,&entry));
    FindClose(find);return cached_mask;
}

static BOOL orbis_program_import_has(const char *wanted)
{
    for(unsigned i=0;i<ARRAY_SIZE(orbis_preset_imports);i++)if(!lstrcmpiA(wanted,orbis_preset_imports[i]))
        return !!(orbis_program_import_mask()&(1u<<i));
    return FALSE;
}

static BOOL orbis_native_dll_available(const char *dll)
{
    DWORD type=0;WCHAR path[MAX_PATH],local[MAX_PATH];const WCHAR *directory;
    if(!orbis_path_target()||!GetBinaryTypeW(orbis_execution_target,&type))return FALSE;
    lstrcpynW(local,orbis_execution_target,ARRAY_SIZE(local));WCHAR *slash=wcsrchr(local,L'\\');
    WCHAR *other=wcsrchr(local,L'/');if(other&&(!slash||other>slash))slash=other;
    if(slash){slash[1]=0;WCHAR name[40];
        if(MultiByteToWideChar(CP_UTF8,0,dll,-1,name,ARRAY_SIZE(name))){
            int local_size=swprintf(path,ARRAY_SIZE(path),L"%ls%ls.dll",local,name);
            if(local_size>=0&&(size_t)local_size<ARRAY_SIZE(path)&&GetFileAttributesW(path)!=INVALID_FILE_ATTRIBUTES&&
               orbis_pe_matches_target(path))return TRUE;
        }
    }
    directory=type==SCS_32BIT_BINARY?L"C:\\windows\\syswow64\\":L"C:\\windows\\system32\\";
    WCHAR name[40];if(!MultiByteToWideChar(CP_UTF8,0,dll,-1,name,ARRAY_SIZE(name)))return FALSE;
    int written=swprintf(path,ARRAY_SIZE(path),L"%ls%ls.dll",directory,name);
    if(written<0||(size_t)written>=ARRAY_SIZE(path))return FALSE;
    return GetFileAttributesW(path)!=INVALID_FILE_ATTRIBUTES;
}

static BOOL orbis_pe_matches_target(const WCHAR *path)
{
    DWORD target=0,read=0,signature=0;IMAGE_DOS_HEADER dos={0};IMAGE_FILE_HEADER image={0};LARGE_INTEGER offset={0};
    if(!GetBinaryTypeW(orbis_execution_target,&target))return FALSE;
    HANDLE file=CreateFileW(path,GENERIC_READ,FILE_SHARE_READ|FILE_SHARE_WRITE|FILE_SHARE_DELETE,NULL,OPEN_EXISTING,FILE_ATTRIBUTE_NORMAL,NULL);
    if(file==INVALID_HANDLE_VALUE)return FALSE;
    BOOL ok=ReadFile(file,&dos,sizeof(dos),&read,NULL)&&read==sizeof(dos)&&dos.e_magic==IMAGE_DOS_SIGNATURE&&dos.e_lfanew>=0&&dos.e_lfanew<0x100000;
    offset.QuadPart=dos.e_lfanew;
    if(ok)ok=SetFilePointerEx(file,offset,NULL,FILE_BEGIN)&&ReadFile(file,&signature,sizeof(signature),&read,NULL)&&read==sizeof(signature)&&signature==IMAGE_NT_SIGNATURE&&
              ReadFile(file,&image,sizeof(image),&read,NULL)&&read==sizeof(image);
    CloseHandle(file);
    if(!ok)return FALSE;
    return target==SCS_32BIT_BINARY?image.Machine==IMAGE_FILE_MACHINE_I386:
           target==SCS_64BIT_BINARY?image.Machine==IMAGE_FILE_MACHINE_AMD64:FALSE;
}

static void orbis_preset_add(HWND dialog,const char *label,const char *value)
{
    WCHAR wide_label[64];if(orbis_dll_preset_count>=ARRAY_SIZE(orbis_dll_preset_values))return;
    snprintf(orbis_dll_preset_labels[orbis_dll_preset_count],sizeof(orbis_dll_preset_labels[0]),"%s",label);
    snprintf(orbis_dll_preset_values[orbis_dll_preset_count],sizeof(orbis_dll_preset_values[0]),"%s",value);
    if(!MultiByteToWideChar(CP_UTF8,0,label,-1,wide_label,ARRAY_SIZE(wide_label)))return;
    SendDlgItemMessageW(dialog,IDC_ORBIS_DLL_PRESET,CB_ADDSTRING,0,(LPARAM)wide_label);
    orbis_dll_preset_count++;
}

static void orbis_select_dll_preset(HWND dialog,const WCHAR *value,const char *source)
{
    char current[1024];int selected=-1;
    if(source&&!strcmp(source,"custom")){selected=(int)orbis_dll_preset_count-1;SendDlgItemMessageW(dialog,IDC_ORBIS_DLL_PRESET,CB_SETCURSEL,selected,0);return;}
    if(source&&!strcmp(source,"default")){SendDlgItemMessageW(dialog,IDC_ORBIS_DLL_PRESET,CB_SETCURSEL,0,0);return;}
    if(source&&strncmp(source,"preset:",7)==0){
        for(unsigned i=0;i<orbis_dll_preset_count;i++)if(!strcmp(source+7,orbis_dll_preset_labels[i])){selected=(int)i;break;}
    }
    if(selected<0&&WideCharToMultiByte(CP_UTF8,WC_ERR_INVALID_CHARS,value,-1,current,sizeof(current),NULL,NULL))
        for(unsigned i=0;i<orbis_dll_preset_count;i++)if(!strcmp(current,orbis_dll_preset_values[i])){selected=(int)i;break;}
    if(selected<0&&orbis_dll_preset_count)selected=(int)orbis_dll_preset_count-1;
    SendDlgItemMessageW(dialog,IDC_ORBIS_DLL_PRESET,CB_SETCURSEL,selected,0);
}

static void orbis_populate_dll_presets(HWND dialog)
{
    DWORD type=0;WCHAR local[MAX_PATH],directory[MAX_PATH];
    SendDlgItemMessageW(dialog,IDC_ORBIS_DLL_PRESET,CB_RESETCONTENT,0,0);orbis_dll_preset_count=0;
    if(!current_app){EnableWindow(GetDlgItem(dialog,IDC_ORBIS_DLL_PRESET),FALSE);return;}
    EnableWindow(GetDlgItem(dialog,IDC_ORBIS_DLL_PRESET),TRUE);
    orbis_preset_add(dialog,"Wine defaults","");
    if(orbis_program_import_has("d3d8")&&orbis_native_dll_available("d3d8"))
        orbis_preset_add(dialog,"DXVK D3D8","d3d8=native");
    if(orbis_program_import_has("d3d9")){
        if(orbis_native_dll_available("d3d9")){
            orbis_preset_add(dialog,"DXVK D3D9","d3d9=native");
            if(orbis_program_import_has("dxgi"))orbis_preset_add(dialog,"DXVK D3D9 + builtin DXGI","d3d9=native;dxgi=builtin");
        }
        orbis_preset_add(dialog,"Wine builtin D3D9","d3d9=builtin");
    }
    if((orbis_program_import_has("d3d11")||orbis_program_import_has("d3d10")||orbis_program_import_has("d3d10core"))&&
       orbis_native_dll_available("d3d10core")&&orbis_native_dll_available("d3d11")&&orbis_native_dll_available("dxgi"))
        orbis_preset_add(dialog,"DXVK D3D11","d3d10core=native;d3d11=native;dxgi=native");
    if((orbis_program_import_has("d3d12")||orbis_program_import_has("d3d12core"))&&
       orbis_native_dll_available("d3d12")&&orbis_native_dll_available("d3d12core"))
        orbis_preset_add(dialog,"VKD3D-Proton D3D12","d3d12=native,builtin;d3d12core=native,builtin");
    if(orbis_program_import_has("ddraw")&&orbis_native_dll_available("ddraw"))
        orbis_preset_add(dialog,"Hardware DirectDraw","ddraw=native");
    if(orbis_program_import_has("dinput")&&orbis_native_dll_available("dinput"))
        orbis_preset_add(dialog,"OrbisDesk DirectInput","dinput=native,builtin");
    if(orbis_program_import_has("opengl32")&&orbis_native_dll_available("opengl32"))
        orbis_preset_add(dialog,"Native OpenGL provider","opengl32=native");
    if(GetBinaryTypeW(orbis_execution_target,&type)){
        lstrcpynW(directory,orbis_execution_target,ARRAY_SIZE(directory));WCHAR *slash=wcsrchr(directory,L'\\');
        if(slash){slash[1]=0;int written=swprintf(local,ARRAY_SIZE(local),L"%lsdinput8.dll",directory);
           if(written>=0&&(size_t)written<ARRAY_SIZE(local)&&GetFileAttributesW(local)!=INVALID_FILE_ATTRIBUTES&&
              orbis_pe_matches_target(local)&&orbis_program_import_has("dinput8"))
            orbis_preset_add(dialog,"Native DInput8 first","dinput8=native,builtin");}
    }
    orbis_preset_add(dialog,"Custom (edit below)","");
    SendDlgItemMessageW(dialog,IDC_ORBIS_DLL_PRESET,CB_SETCURSEL,0,0);
}
static BOOL orbis_sidecar_set(const char *name, const char *value)
{
    WCHAR path[MAX_PATH+32],full[MAX_PATH];DWORD length,got=0,wrote=0;char old[4096]={0},next[4096]={0};
    char *line;
    if(!orbis_path_target())return TRUE;
    length=GetFullPathNameW(orbis_execution_target,MAX_PATH,full,NULL);
    if(!length || length>=MAX_PATH || length+24>=ARRAY_SIZE(path))return FALSE;
    wcscpy(path,full);wcscat(path,L".orbisdesk-settings");
    HANDLE input=CreateFileW(path,GENERIC_READ,FILE_SHARE_READ|FILE_SHARE_WRITE,NULL,OPEN_EXISTING,FILE_ATTRIBUTE_NORMAL,NULL);
    if(input!=INVALID_HANDLE_VALUE){if(!ReadFile(input,old,sizeof(old)-1,&got,NULL)||got>=sizeof(old)-1){CloseHandle(input);return FALSE;}CloseHandle(input);old[got]=0;}
    else if(GetLastError()!=ERROR_FILE_NOT_FOUND && GetLastError()!=ERROR_PATH_NOT_FOUND)return FALSE;
    line=old;
    while(line && *line){
        char *end=strchr(line,'\n');if(end)*end=0;
        size_t n=strlen(line);if(n && line[n-1]=='\r')line[n-1]=0;
        if((strncmp(line,name,strlen(name)) || line[strlen(name)]!='=') && *line){
            const size_t have=strlen(next),add=strlen(line);
            if(have+add+2>=sizeof(next))return FALSE;
            if(have)next[have]='\n';
            memcpy(next+have+(have?1:0),line,add);next[have+(have?1:0)+add]=0;
        }
        if(!end)break;line=end+1;
    }
    if(value){
        const size_t have=strlen(next),add=strlen(name)+1+strlen(value);
        if(have+add+2>=sizeof(next))return FALSE;
        if(have)next[have]='\n';
        char *put=next+have+(have?1:0);sprintf(put,"%s=%s",name,value);
    }
    WCHAR temporary[MAX_PATH+40];wcscpy(temporary,path);wcscat(temporary,L".tmp");
    HANDLE output=CreateFileW(temporary,GENERIC_WRITE,FILE_SHARE_READ,NULL,CREATE_ALWAYS,FILE_ATTRIBUTE_NORMAL,NULL);
    if(output==INVALID_HANDLE_VALUE)return FALSE;
    const DWORD size=(DWORD)strlen(next);const BOOL ok=WriteFile(output,next,size,&wrote,NULL)&&wrote==size&&FlushFileBuffers(output);
    CloseHandle(output);
    if(!ok){DeleteFileW(temporary);return FALSE;}
    if(!MoveFileExW(temporary,path,MOVEFILE_REPLACE_EXISTING|MOVEFILE_WRITE_THROUGH)){DeleteFileW(temporary);return FALSE;}
    return TRUE;
}
static BOOL orbis_sidecar_get(const char *name,char *value,DWORD size)
{
    WCHAR path[MAX_PATH+32],full[MAX_PATH];DWORD length,got=0;
    char data[4096]={0};
    if(!orbis_path_target())return FALSE;
    length=GetFullPathNameW(orbis_execution_target,MAX_PATH,full,NULL);
    if(!length || length>=MAX_PATH || length+24>=ARRAY_SIZE(path))return FALSE;
    wcscpy(path,full);wcscat(path,L".orbisdesk-settings");
    HANDLE file=CreateFileW(path,GENERIC_READ,FILE_SHARE_READ|FILE_SHARE_WRITE,NULL,OPEN_EXISTING,FILE_ATTRIBUTE_NORMAL,NULL);
    if(file==INVALID_HANDLE_VALUE)return FALSE;
    const BOOL read_ok=ReadFile(file,data,sizeof(data)-1,&got,NULL);CloseHandle(file);
    if(!read_ok || got>=sizeof(data)-1)return FALSE;data[got]=0;
    const size_t key_size=strlen(name);char *line=data;
    while(line && *line)
    {
        char *end=strchr(line,'\n');if(end)*end=0;
        size_t n=strlen(line);if(n && line[n-1]=='\r')line[n-1]=0;
        if(!strncmp(line,name,key_size) && line[key_size]=='=')
        {lstrcpynA(value,line+key_size+1,(int)size);return TRUE;}
        if(!end)break;line=end+1;
    }
    return FALSE;
}
static void orbis_dll_registry_key(WCHAR *key,size_t count)
{
    const WCHAR *name=current_app;
    if(orbis_path_target())
    {
        const WCHAR *slash=wcsrchr(orbis_execution_target,L'\\');
        const WCHAR *other=wcsrchr(orbis_execution_target,L'/');
        if(other&&(!slash||other>slash))slash=other;
        if(slash&&slash[1])name=slash+1;
    }
    swprintf(key,count,L"Software\\Wine\\AppDefaults\\%ls\\DllOverrides",name?name:L"");
}
static BOOL orbis_path_target(void)
{
    return orbis_execution_target && (wcschr(orbis_execution_target,'\\') || wcschr(orbis_execution_target,'/'));
}
static int orbis_execution_mode(void)
{
    WCHAR path[MAX_PATH],key[MAX_PATH+64],*value=NULL,*stored;char sidecar[32];
    int mode;
    if(!current_app)return PW_EXEC_AUTO;
    if(orbis_sidecar_get("execution_mode",sidecar,sizeof(sidecar)))
    {
        WCHAR wide[32];
        if(MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,sidecar,-1,wide,ARRAY_SIZE(wide)))return pw_execution_parse(wide);
    }
    if(orbis_path_target() && pw_execution_key(orbis_execution_target,path,key))
    {
        stored=get_reg_key(HKEY_CURRENT_USER,key,L"ExecutablePath",NULL);
        if(stored && !wcsicmp(stored,path))value=get_reg_key(HKEY_CURRENT_USER,key,L"Mode",NULL);
        free(stored);
    }
    if(!value)value=get_reg_key(config_key,keypath(L""),L"OrbisExecutionMode",NULL);
    if(value){mode=pw_execution_parse(value);free(value);return mode;}
    value=get_reg_key(config_key,keypath(L""),L"OrbisRunsAlone",L"");
    mode=!pw_execution_retired_seed(current_app) && value && (value[0]=='Y' || value[0]=='y')?PW_EXEC_EXCLUSIVE:PW_EXEC_AUTO;
    free(value);return mode;
}
static void orbis_update_execution(HWND dialog)
{
    static const WCHAR *help[]={L"Uses desktop guests; asks before an exclusive restart.",
        L"Keeps desktop apps open; fails instead of restarting.",
        L"Runs in its own native process (needs the GoldHEN loader); per-program DLL overrides apply.",
        L"Closes desktop apps and restarts OrbisDesk for this program.",
        L"As Exclusive; a 32-bit program uses the x86 translator instead of native WoW64."};
    orbis_execution_selection=orbis_execution_mode();
    EnableWindow(GetDlgItem(dialog,IDC_ORBIS_EXECUTION),current_app!=NULL);
    SendDlgItemMessageW(dialog,IDC_ORBIS_EXECUTION,CB_SETCURSEL,orbis_execution_selection,0);
    SetDlgItemTextW(dialog,IDC_ORBIS_EXECUTION_HELP,current_app?help[orbis_execution_selection]:L"Select an application. Added EXEs use their full path.");
    orbis_update_dll_overrides(dialog);
}
static void orbis_update_dll_overrides(HWND dialog)
{
    WCHAR key[MAX_PATH+64],text[1024]=L"",name[64],value[64],help[160];DWORD index=0;
    char sidecar[2048],source[96];
    if(!current_app){SetDlgItemTextW(dialog,IDC_ORBIS_DLL_OVERRIDES,L"");SetDlgItemTextW(dialog,IDC_ORBIS_DLL_HELP,L"");EnableWindow(GetDlgItem(dialog,IDC_ORBIS_DLL_OVERRIDES),FALSE);return;}
    orbis_populate_dll_presets(dialog);
    source[0]=0;
    orbis_sidecar_get("dll_source",source,sizeof(source));
    if(!source[0])strcpy(source,"registry or registry seed");
    if(orbis_sidecar_get("dll_overrides",sidecar,sizeof(sidecar)))
    {
        MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,sidecar,-1,text,ARRAY_SIZE(text));
        EnableWindow(GetDlgItem(dialog,IDC_ORBIS_DLL_OVERRIDES),TRUE);
        SetDlgItemTextW(dialog,IDC_ORBIS_DLL_OVERRIDES,text);
        orbis_select_dll_preset(dialog,text,source);
        if(text[0])strncat(source,"; Separate processes required",sizeof(source)-strlen(source)-1);
        if(!MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,source,-1,help,ARRAY_SIZE(help)))wcscpy(help,L"registry or registry seed");
        SetDlgItemTextW(dialog,IDC_ORBIS_DLL_HELP,help);
        return;
    }
    orbis_dll_registry_key(key,ARRAY_SIZE(key));
    HKEY root;
    if(!RegOpenKeyW(HKEY_CURRENT_USER,key,&root))
    {
        for(;;)
        {
            DWORD name_size=ARRAY_SIZE(name),value_size=sizeof(value),type=0;WCHAR pair[144];
            if(RegEnumValueW(root,index++,name,&name_size,NULL,&type,(BYTE *)value,&value_size))break;
            if(type!=REG_SZ || !value[0])continue;
            swprintf(pair,ARRAY_SIZE(pair),L"%ls=%ls",name,value);
            if(wcslen(text)+wcslen(pair)+(text[0]?2:1)>=ARRAY_SIZE(text))break;
            if(text[0])wcscat(text,L";");
            wcscat(text,pair);
        }
        RegCloseKey(root);
    }
    EnableWindow(GetDlgItem(dialog,IDC_ORBIS_DLL_OVERRIDES),TRUE);
    SetDlgItemTextW(dialog,IDC_ORBIS_DLL_OVERRIDES,text);
    orbis_select_dll_preset(dialog,text,source);
    if(text[0])strncat(source,"; Separate processes required",sizeof(source)-strlen(source)-1);
    if(!MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,source,-1,help,ARRAY_SIZE(help)))wcscpy(help,L"registry or registry seed");
    SetDlgItemTextW(dialog,IDC_ORBIS_DLL_HELP,help);
}

static void orbis_force_separate(HWND dialog)
{
    WCHAR path[MAX_PATH],key[MAX_PATH+64];
    if(orbis_path_target())
    {
        if(pw_execution_key(orbis_execution_target,path,key))
        {
            set_reg_key(HKEY_CURRENT_USER,key,L"ExecutablePath",path);
            set_reg_key(HKEY_CURRENT_USER,key,L"Mode",L"separate");
            orbis_sidecar_set("execution_mode","separate");
        }
    }
    else
    {
        set_reg_key(config_key,keypath(L""),L"OrbisExecutionMode",L"separate");
        set_reg_key(config_key,keypath(L""),L"OrbisRunsAlone",NULL);
    }
    orbis_execution_selection=PW_EXEC_SEPARATE;
    SendDlgItemMessageW(dialog,IDC_ORBIS_EXECUTION,CB_SETCURSEL,PW_EXEC_SEPARATE,0);
}
static BOOL orbis_dlls_need_separate(const char *dlls)
{
    DWORD binary_type=0;
    if(!dlls || !*dlls)return FALSE;
    if(!orbis_path_target() || !GetBinaryTypeW(orbis_execution_target,&binary_type) || binary_type!=SCS_32BIT_BINARY)return TRUE;
    char list[2048];lstrcpynA(list,dlls,sizeof(list));
    for(char *cursor=list;*cursor;)
    {
        char *end=strchr(cursor,';');if(end)*end=0;
        char *equals=strchr(cursor,'=');if(!equals || equals==cursor || !equals[1])return TRUE;
        *equals++=0;
        if((strcmp(cursor,"d3d8") && strcmp(cursor,"d3d9")) || strcmp(equals,"builtin"))return TRUE;
        if(!end)break;cursor=end+1;
    }
    return FALSE;
}

static BOOL orbis_save_dll_overrides(HWND dialog)
{
    WCHAR input[1024],key[MAX_PATH+64],name[64],order[64];char ascii[2048],validate[2048],sidecar[2048];unsigned count=0;
    GetDlgItemTextW(dialog,IDC_ORBIS_DLL_OVERRIDES,input,ARRAY_SIZE(input));
    if(!WideCharToMultiByte(CP_UTF8,WC_ERR_INVALID_CHARS,input,-1,ascii,sizeof(ascii),NULL,NULL))
    {MessageBoxW(dialog,L"DLL overrides must use ASCII DLL names and supported load orders.",L"OrbisDesk",MB_OK|MB_ICONWARNING);return FALSE;}
    for(char *p=ascii;*p;++p)if(*p>='A'&&*p<='Z')*p=(char)(*p-'A'+'a');
    strcpy(validate,ascii);sidecar[0]=0;
    for(char *cursor=validate;*cursor;)
    {
        char *end=strchr(cursor,';');if(end)*end=0;
        if(end&&!end[1]){MessageBoxW(dialog,L"Remove the trailing semicolon from the DLL override list.",L"OrbisDesk",MB_OK|MB_ICONWARNING);return FALSE;}
        char *equals=strchr(cursor,'=');if(!equals || equals==cursor || !equals[1])
            {MessageBoxW(dialog,L"Use dll=order pairs separated by semicolons, for example d3d9=native;dxgi=builtin.",L"OrbisDesk",MB_OK|MB_ICONWARNING);return FALSE;}
        *equals++=0;size_t length=strlen(cursor);
        if(length>4 && !strcmp(cursor+length-4,".dll")){cursor[length-4]=0;length-=4;}
        if(length>32)
            {MessageBoxW(dialog,L"DLL names may contain at most 32 letters, digits, dots, underscores or hyphens.",L"OrbisDesk",MB_OK|MB_ICONWARNING);return FALSE;}
        for(char *c=cursor;*c;++c)if(!((*c>='a'&&*c<='z')||(*c>='0'&&*c<='9')||*c=='.'||*c=='_'||*c=='-'))
            {MessageBoxW(dialog,L"DLL names may contain only letters, digits, dots, underscores or hyphens.",L"OrbisDesk",MB_OK|MB_ICONWARNING);return FALSE;}
        if(strcmp(equals,"native")&&strcmp(equals,"builtin")&&strcmp(equals,"native,builtin")&&strcmp(equals,"builtin,native")&&strcmp(equals,"disabled"))
            {MessageBoxW(dialog,L"Supported load orders are native, builtin, native,builtin, builtin,native, or disabled.",L"OrbisDesk",MB_OK|MB_ICONWARNING);return FALSE;}
        for(char *scan=sidecar;*scan;)
        {
            char *end=strchr(scan,';');size_t have=end?(size_t)(end-scan):strlen(scan);
            if(have>length && scan[length]=='=' && !strncmp(scan,cursor,length))
                {MessageBoxW(dialog,L"Each DLL can appear only once.",L"OrbisDesk",MB_OK|MB_ICONWARNING);return FALSE;}
            if(!end)break;scan=end+1;
        }
        if(++count>16){MessageBoxW(dialog,L"At most 16 DLL overrides can be set.",L"OrbisDesk",MB_OK|MB_ICONWARNING);return FALSE;}
        if(*sidecar)strcat(sidecar,";");
        strcat(sidecar,cursor);strcat(sidecar,"=");strcat(sidecar,equals);
        if(!end)break;cursor=end+1;
    }
    if(!current_app)return FALSE;
    orbis_dll_registry_key(key,ARRAY_SIZE(key));
    HKEY root;LONG rc=RegCreateKeyExW(HKEY_CURRENT_USER,key,0,NULL,0,KEY_SET_VALUE|KEY_QUERY_VALUE,NULL,&root,NULL);
    if(rc){MessageBoxW(dialog,L"The DLL overrides could not be saved to the Wine registry.",L"OrbisDesk",MB_OK|MB_ICONERROR);return FALSE;}
    for(DWORD index=0;;)
    {
        WCHAR old[64];DWORD size=ARRAY_SIZE(old);
        rc=RegEnumValueW(root,index,old,&size,NULL,NULL,NULL,NULL);
        if(rc==ERROR_NO_MORE_ITEMS)break;
        if(rc){RegCloseKey(root);return FALSE;}
        if(RegDeleteValueW(root,old)){RegCloseKey(root);return FALSE;}
    }
    char *cursor=sidecar;
    while(*cursor)
    {
        char *end=strchr(cursor,';');if(end)*end=0;char *equals=strchr(cursor,'=');*equals++=0;
        MultiByteToWideChar(CP_UTF8,0,cursor,-1,name,ARRAY_SIZE(name));MultiByteToWideChar(CP_UTF8,0,equals,-1,order,ARRAY_SIZE(order));
        rc=RegSetValueExW(root,name,0,REG_SZ,(const BYTE *)order,(DWORD)((wcslen(order)+1)*sizeof(WCHAR)));
        if(rc){RegCloseKey(root);return FALSE;}
        if(!end)break;cursor=end+1;
    }
    RegCloseKey(root);
    if(orbis_path_target()&&(!orbis_sidecar_set("dll_overrides",sidecar)||
       !orbis_sidecar_set("dll_source",sidecar[0]?"custom":"default")))
    {MessageBoxW(dialog,L"The registry changed, but the shared per-program settings file could not be written.",L"OrbisDesk",MB_OK|MB_ICONERROR);return FALSE;}
    if(orbis_dlls_need_separate(sidecar))
    {
        orbis_force_separate(dialog);
        MessageBoxW(dialog,L"This program has custom DLL overrides. Execution mode is set to Separate processes so Wine can apply its per-program AppDefaults.",L"OrbisDesk",MB_OK|MB_ICONINFORMATION);
    }
    RegFlushKey(HKEY_CURRENT_USER);
    orbis_update_dll_overrides(dialog);
    return TRUE;
}
static void orbis_on_dll_preset(HWND dialog)
{
    int selected=(int)SendDlgItemMessageW(dialog,IDC_ORBIS_DLL_PRESET,CB_GETCURSEL,0,0);
    if(selected<0||(unsigned)selected>=orbis_dll_preset_count)return;
    if(!strcmp(orbis_dll_preset_labels[selected],"Custom (edit below)"))return;
    SetDlgItemTextA(dialog,IDC_ORBIS_DLL_OVERRIDES,orbis_dll_preset_values[selected]);
    if(!orbis_save_dll_overrides(dialog))return;
    if(orbis_path_target()){
        char source[96];snprintf(source,sizeof(source),"preset:%s",orbis_dll_preset_labels[selected]);
        if(!orbis_sidecar_set("dll_source",source)){
            MessageBoxW(dialog,L"The registry changed, but the preset label could not be saved beside this executable.",L"OrbisDesk",MB_OK|MB_ICONERROR);return;
        }
    }
    SendMessageW(GetParent(dialog),PSM_CHANGED,(WPARAM)dialog,0);
    orbis_update_execution(dialog);
}
static void orbis_on_execution_change(HWND dialog)
{
    static const char *sidecar_modes[]={"auto","guest","separate","exclusive","translator"};
    int mode=(int)SendDlgItemMessageW(dialog,IDC_ORBIS_EXECUTION,CB_GETCURSEL,0,0);
    WCHAR path[MAX_PATH],key[MAX_PATH+64],*stored;
    WCHAR dll_input[1024];
    if(!current_app || mode<0 || mode>=PW_EXEC_COUNT)return;
    GetDlgItemTextW(dialog,IDC_ORBIS_DLL_OVERRIDES,dll_input,ARRAY_SIZE(dll_input));
    char dll_ascii[2048];
    if(!WideCharToMultiByte(CP_UTF8,WC_ERR_INVALID_CHARS,dll_input,-1,dll_ascii,sizeof(dll_ascii),NULL,NULL))dll_ascii[0]=1,dll_ascii[1]=0;
    if((mode==PW_EXEC_AUTO || mode==PW_EXEC_GUEST) && orbis_dlls_need_separate(dll_ascii))
    {
        orbis_force_separate(dialog);
        MessageBoxW(dialog,L"This program has DLL overrides that Wine cannot honor inside the shared desktop guest. Its execution mode stays at Separate processes until the overrides are cleared.",L"OrbisDesk",MB_OK|MB_ICONINFORMATION);
        orbis_update_execution(dialog);return;
    }
    if(orbis_path_target())
    {
        if(!pw_execution_key(orbis_execution_target,path,key))return;
        stored=get_reg_key(HKEY_CURRENT_USER,key,L"ExecutablePath",NULL);
        if(stored && wcsicmp(stored,path))
        {
            free(stored);MessageBoxW(dialog,L"This execution profile belongs to a different path. No setting was changed.",L"OrbisDesk",MB_OK|MB_ICONERROR);
            orbis_update_execution(dialog);return;
        }
        free(stored);set_reg_key(HKEY_CURRENT_USER,key,L"ExecutablePath",path);
        if(!orbis_sidecar_set("execution_mode",sidecar_modes[mode]))
        {
            MessageBoxW(dialog,L"The per-program setting could not be saved beside this executable.",L"OrbisDesk",MB_OK|MB_ICONERROR);
            orbis_update_execution(dialog);return;
        }
        set_reg_key(HKEY_CURRENT_USER,key,L"Mode",pw_execution_names[mode]);
    }
    else
    {
        set_reg_key(config_key,keypath(L""),L"OrbisExecutionMode",pw_execution_names[mode]);
        set_reg_key(config_key,keypath(L""),L"OrbisRunsAlone",NULL);
    }
    orbis_update_execution(dialog);SendMessageW(GetParent(dialog),PSM_CHANGED,(WPARAM)dialog,0);
}
static void orbis_create_execution(HWND dialog)
{
    RECT list,rect,row={0,0,0,128},label={17,174,98,184},combo={100,171,245,247},help={100,190,245,210};
    RECT preset_label={17,222,98,232},preset_combo={100,219,245,285},dll_label={17,244,98,254};
    RECT dll_edit={100,241,245,257},dll_help={100,260,245,273};
    HWND listview=GetDlgItem(dialog,IDC_APP_LISTVIEW),child,control;
    static const WCHAR *choices[]={L"Automatic (recommended)",L"Inside the desktop",L"Separate processes (GoldHEN loader)",L"Exclusive (restart desktop)",L"Exclusive, x86 translator (32-bit)"};unsigned i;
    if(!listview)return;
    MapDialogRect(dialog,&row);MapDialogRect(dialog,&label);MapDialogRect(dialog,&combo);MapDialogRect(dialog,&help);
    MapDialogRect(dialog,&preset_label);MapDialogRect(dialog,&preset_combo);MapDialogRect(dialog,&dll_label);MapDialogRect(dialog,&dll_edit);MapDialogRect(dialog,&dll_help);
    GetWindowRect(listview,&list);MapWindowPoints(NULL,dialog,(POINT *)&list,2);
    for(child=GetWindow(dialog,GW_CHILD);child;child=GetWindow(child,GW_HWNDNEXT))
    {
        if(child==listview)continue;
        GetWindowRect(child,&rect);MapWindowPoints(NULL,dialog,(POINT *)&rect,2);
        if(rect.top>=list.bottom)SetWindowPos(child,0,rect.left,rect.top-row.bottom,0,0,SWP_NOSIZE|SWP_NOZORDER|SWP_NOACTIVATE);
    }
    SetWindowPos(listview,0,0,0,list.right-list.left,list.bottom-list.top-row.bottom,SWP_NOMOVE|SWP_NOZORDER|SWP_NOACTIVATE);
    control=CreateWindowExW(0,L"Static",L"Execution &mode:",WS_CHILD|WS_VISIBLE,label.left,label.top,label.right-label.left,label.bottom-label.top,dialog,0,GetModuleHandleW(NULL),NULL);
    SendMessageW(control,WM_SETFONT,SendMessageW(dialog,WM_GETFONT,0,0),FALSE);
    control=CreateWindowExW(0,L"ComboBox",L"",WS_CHILD|WS_VISIBLE|WS_TABSTOP|WS_DISABLED|WS_VSCROLL|CBS_DROPDOWNLIST,
        combo.left,combo.top,combo.right-combo.left,combo.bottom-combo.top,dialog,(HMENU)(INT_PTR)IDC_ORBIS_EXECUTION,GetModuleHandleW(NULL),NULL);
    SendMessageW(control,WM_SETFONT,SendMessageW(dialog,WM_GETFONT,0,0),FALSE);
    for(i=0;i<PW_EXEC_COUNT;i++)SendMessageW(control,CB_ADDSTRING,0,(LPARAM)choices[i]);
    control=CreateWindowExW(0,L"Static",L"",WS_CHILD|WS_VISIBLE,help.left,help.top,help.right-help.left,help.bottom-help.top,dialog,(HMENU)(INT_PTR)IDC_ORBIS_EXECUTION_HELP,GetModuleHandleW(NULL),NULL);
    SendMessageW(control,WM_SETFONT,SendMessageW(dialog,WM_GETFONT,0,0),FALSE);
    control=CreateWindowExW(0,L"Static",L"DLL preset:",WS_CHILD|WS_VISIBLE,preset_label.left,preset_label.top,preset_label.right-preset_label.left,preset_label.bottom-preset_label.top,dialog,0,GetModuleHandleW(NULL),NULL);
    SendMessageW(control,WM_SETFONT,SendMessageW(dialog,WM_GETFONT,0,0),FALSE);
    control=CreateWindowExW(0,L"ComboBox",L"",WS_CHILD|WS_VISIBLE|WS_TABSTOP|WS_DISABLED|WS_VSCROLL|CBS_DROPDOWNLIST,
        preset_combo.left,preset_combo.top,preset_combo.right-preset_combo.left,preset_combo.bottom-preset_combo.top,dialog,(HMENU)(INT_PTR)IDC_ORBIS_DLL_PRESET,GetModuleHandleW(NULL),NULL);
    SendMessageW(control,WM_SETFONT,SendMessageW(dialog,WM_GETFONT,0,0),FALSE);
    control=CreateWindowExW(0,L"Static",L"Overrides:",WS_CHILD|WS_VISIBLE,dll_label.left,dll_label.top,dll_label.right-dll_label.left,dll_label.bottom-dll_label.top,dialog,0,GetModuleHandleW(NULL),NULL);
    SendMessageW(control,WM_SETFONT,SendMessageW(dialog,WM_GETFONT,0,0),FALSE);
    control=CreateWindowExW(WS_EX_CLIENTEDGE,L"Edit",L"",WS_CHILD|WS_VISIBLE|WS_TABSTOP|ES_AUTOHSCROLL,
        dll_edit.left,dll_edit.top,dll_edit.right-dll_edit.left,dll_edit.bottom-dll_edit.top,dialog,(HMENU)(INT_PTR)IDC_ORBIS_DLL_OVERRIDES,GetModuleHandleW(NULL),NULL);
    SendMessageW(control,WM_SETFONT,SendMessageW(dialog,WM_GETFONT,0,0),FALSE);
    SendMessageW(control,EM_LIMITTEXT,1023,0);
    control=CreateWindowExW(0,L"Static",L"Registry or registry seed",WS_CHILD|WS_VISIBLE,
        dll_help.left,dll_help.top,dll_help.right-dll_help.left,dll_help.bottom-dll_help.top,dialog,(HMENU)(INT_PTR)IDC_ORBIS_DLL_HELP,GetModuleHandleW(NULL),NULL);
    SendMessageW(control,WM_SETFONT,SendMessageW(dialog,WM_GETFONT,0,0),FALSE);
}
static void orbis_load_profiles(HWND listview)
{
    HKEY root,key;DWORD i=0,size;WCHAR name[64],path[MAX_PATH],normalized[MAX_PATH],identity[MAX_PATH+64];
    if(RegOpenKeyW(HKEY_CURRENT_USER,L"Software\\OrbisDesk\\Execution",&root))return;
    for(;;i++)
    {
        size=ARRAY_SIZE(name);if(RegEnumKeyExW(root,i,name,&size,NULL,NULL,NULL,NULL))break;
        if(RegOpenKeyW(root,name,&key))continue;
        size=sizeof(path);
        if(!RegGetValueW(key,NULL,L"ExecutablePath",RRF_RT_REG_SZ,NULL,path,&size) && pw_execution_key(path,normalized,identity))
        {
            const WCHAR *leaf=wcsrchr(identity,'\\');
            if(leaf && !wcsicmp(leaf+1,name))add_listview_item(listview,path,wcsdup(path));
        }
        RegCloseKey(key);
    }
    RegCloseKey(root);
}
static void orbis_create_added_keys(void)
{
    HKEY root,key;unsigned i;
    if(!RegCreateKeyExW(config_key,L"AppDefaults",0,NULL,0,MAXIMUM_ALLOWED,NULL,&root,NULL))
    {
        for(i=0;i<orbis_added_count;i++)
            if(!RegCreateKeyExW(root,orbis_added[i],0,NULL,0,MAXIMUM_ALLOWED,NULL,&key,NULL))RegCloseKey(key);
        RegCloseKey(root);
    }
    for(i=0;i<orbis_added_count;i++)free(orbis_added[i]);
    orbis_added_count=0;
}
