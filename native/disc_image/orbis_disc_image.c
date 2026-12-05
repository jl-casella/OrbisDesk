/* SPDX-License-Identifier: MIT */
/* C:\orbis\disc-image.exe: OrbisDesk's disc images (docs/DISC_IMAGES.md).
 *
 *   disc-image.exe <image.iso>   mount: the image's files become drive M:, a CD-ROM with the disc's label
 *   disc-image.exe               choose an image, then mount it
 *   disc-image.exe /eject        eject M: (its copied files are deleted)
 *
 * The console cannot mount an image file (no loop device for a title), so "mounting" copies the image's
 * files out, through native/disc_image/disc_image.c, to Z:\orbisdesk\discs\mounted (/data/orbisdesk/discs).
 * platform/ps4/pw_wine_fs.c maps M: there, and ntdll (tools/build-wine-directory-ps4.py) answers for M: as
 * Windows does for a CD-ROM: DRIVE_CDROM, the disc's label, serial number and file system, read from
 * Z:\orbisdesk\discs\mounted.txt. The copy is made in Z:\orbisdesk\discs\extracting and renamed only when
 * complete, so M: never shows a partial disc. One image at a time.
 *
 * A guest of OrbisDesk's single process: its arguments come from GetCommandLineW, not the shared C runtime's
 * copy (native/steam/orbis_steam_open.c, own_arguments). Lines "PWDISCIMG ..." go to stderr (the title's log)
 * with OrbisDesk's traces on, and every step to Z:\orbisdesk\discs\disc-image.txt. */
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <commctrl.h>
#include <commdlg.h>
#include <shellapi.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>

#include "disc_image.h"

#define DISCS L"Z:\\orbisdesk\\discs"
#define LONG_DISCS L"\\\\?\\Z:\\orbisdesk\\discs"
#define TITLE L"Disc Image"
#define DRIVE L"M:"

enum {COPY_CHUNK=1<<20,WM_PROGRESS=WM_APP+1,WM_FINISHED=WM_APP+2,ID_CANCEL=100};

/* ---- log ------------------------------------------------------------------------------------- */

static void say(const char *format,...)
{
    char line[1024];va_list args;va_start(args,format);
    int n=vsnprintf(line,sizeof(line)-1,format,args);
    va_end(args);
    if(n<0) return;
    if(n>(int)sizeof(line)-2) n=(int)sizeof(line)-2;
    line[n++]='\n';
    DWORD wrote;
    WCHAR trace[4];
    if(!(GetEnvironmentVariableW(L"PW_TRACE",trace,4)==1 && trace[0]=='0')) {
        HANDLE err=GetStdHandle(STD_ERROR_HANDLE);
        if(err && err!=INVALID_HANDLE_VALUE) WriteFile(err,line,(DWORD)n,&wrote,NULL);
    }
    HANDLE file=CreateFileW(DISCS L"\\disc-image.txt",FILE_APPEND_DATA,FILE_SHARE_READ,NULL,OPEN_ALWAYS,FILE_ATTRIBUTE_NORMAL,NULL);
    if(file!=INVALID_HANDLE_VALUE) {WriteFile(file,line,(DWORD)n,&wrote,NULL);CloseHandle(file);}
}

static void utf8(const WCHAR *in,char *out,int size)
{
    if(!WideCharToMultiByte(CP_UTF8,0,in,-1,out,size,NULL,NULL)) out[0]=0;
}
static void wide(const char *in,WCHAR *out,int size)
{
    if(!MultiByteToWideChar(CP_UTF8,0,in,-1,out,size)) out[0]=0;
}

static int message(UINT flags,const WCHAR *format,...)
{
    WCHAR text[2048];va_list args;va_start(args,format);
    _vsnwprintf(text,ARRAYSIZE(text)-1,format,args);
    text[ARRAYSIZE(text)-1]=0;
    va_end(args);
    return MessageBoxW(NULL,text,TITLE,flags|MB_SETFOREGROUND);
}

/* ---- files ----------------------------------------------------------------------------------- */

static int exists(const WCHAR *path)
{
    return GetFileAttributesW(path)!=INVALID_FILE_ATTRIBUTES;
}

/* path and everything in it; 0 when gone */
static int remove_tree(const WCHAR *path)
{
    DWORD attributes=GetFileAttributesW(path);
    if(attributes==INVALID_FILE_ATTRIBUTES) return 0;
    if(attributes&FILE_ATTRIBUTE_READONLY) SetFileAttributesW(path,attributes&~FILE_ATTRIBUTE_READONLY);
    if(!(attributes&FILE_ATTRIBUTE_DIRECTORY)) return DeleteFileW(path)?0:-1;
    size_t n=wcslen(path);
    WCHAR *pattern=malloc((n+3)*sizeof(WCHAR));
    if(!pattern) return -1;
    swprintf(pattern,n+3,L"%ls\\*",path);
    WIN32_FIND_DATAW found;int rc=0;
    HANDLE search=FindFirstFileW(pattern,&found);
    free(pattern);
    if(search!=INVALID_HANDLE_VALUE) {
        do {
            if(!wcscmp(found.cFileName,L".") || !wcscmp(found.cFileName,L"..")) continue;
            size_t length=n+wcslen(found.cFileName)+2;
            WCHAR *child=malloc(length*sizeof(WCHAR));
            if(!child) {rc=-1;break;}
            swprintf(child,length,L"%ls\\%ls",path,found.cFileName);
            if(remove_tree(child)) rc=-1;
            free(child);
        } while(FindNextFileW(search,&found));
        FindClose(search);
    }
    if(!RemoveDirectoryW(path)) rc=-1;
    return rc;
}

/* mounted.txt: label=, serial=, fs=, image= (UTF-8) */
struct mounted {char label[128],fs[8],image[1024];unsigned serial;int present;};

static void read_mounted(struct mounted *m)
{
    memset(m,0,sizeof(*m));
    m->present=exists(DISCS L"\\mounted");
    HANDLE file=CreateFileW(DISCS L"\\mounted.txt",GENERIC_READ,FILE_SHARE_READ|FILE_SHARE_DELETE,NULL,OPEN_EXISTING,0,NULL);
    if(file==INVALID_HANDLE_VALUE) return;
    char text[2048];DWORD got=0;
    if(!ReadFile(file,text,sizeof(text)-1,&got,NULL)) got=0;
    CloseHandle(file);
    text[got]=0;
    for(char *line=strtok(text,"\r\n");line;line=strtok(NULL,"\r\n")) {
        if(!strncmp(line,"label=",6)) snprintf(m->label,sizeof(m->label),"%s",line+6);
        else if(!strncmp(line,"fs=",3)) snprintf(m->fs,sizeof(m->fs),"%s",line+3);
        else if(!strncmp(line,"image=",6)) snprintf(m->image,sizeof(m->image),"%s",line+6);
        else if(!strncmp(line,"serial=",7)) m->serial=(unsigned)strtoul(line+7,NULL,16);
    }
}

/* M: goes first (a rename: no half-deleted drive), then its description and the files */
static int eject(void)
{
    if(exists(DISCS L"\\mounted") && !MoveFileW(LONG_DISCS L"\\mounted",LONG_DISCS L"\\ejecting")) {
        say("PWDISCIMG eject rename_failed error=%lu",GetLastError());
        return -1;
    }
    DeleteFileW(DISCS L"\\mounted.txt");
    int rc=remove_tree(LONG_DISCS L"\\ejecting");
    say("PWDISCIMG eject removed=%d",rc==0);
    return 0;   /* M: is gone even if a file could not be deleted; the next mount deletes the rest */
}

/* ---- the image ------------------------------------------------------------------------------- */

struct source {HANDLE file;};
static int read_image(void *ctx,uint64_t offset,void *buffer,size_t len)
{
    struct source *s=ctx;
    LARGE_INTEGER at;at.QuadPart=(LONGLONG)offset;
    if(!SetFilePointerEx(s->file,at,NULL,FILE_BEGIN)) return -1;
    unsigned char *out=buffer;
    while(len) {
        DWORD want=len>0x40000000?0x40000000:(DWORD)len,got=0;
        if(!ReadFile(s->file,out,want,&got,NULL) || !got) return -1;
        out+=got;len-=got;
    }
    return 0;
}

struct job
{
    struct di_image image;struct source source;
    WCHAR image_path[MAX_PATH];
    uint64_t total_bytes,done_bytes;unsigned total_files,done_files,folders;
    volatile LONG cancel;
    HWND window;
    char failure[512];
    unsigned char *buffer;
    WCHAR current[MAX_PATH];
};

static int count_entry(void *ctx,const struct di_file *file)
{
    struct job *job=ctx;
    if(file->directory) ++job->folders;
    else {++job->total_files;job->total_bytes+=file->size;}
    return 0;
}

static void set_time(HANDLE file,int64_t mtime)
{
    if(!mtime) return;
    ULARGE_INTEGER t;t.QuadPart=(ULONGLONG)(mtime+11644473600LL)*10000000ULL;
    FILETIME ft;ft.dwLowDateTime=t.LowPart;ft.dwHighDateTime=t.HighPart;
    SetFileTime(file,NULL,NULL,&ft);
}

static int copy_entry(void *ctx,const struct di_file *file)
{
    struct job *job=ctx;
    if(job->cancel) return 2;
    WCHAR relative[2048],path[2400];
    wide(file->path,relative,ARRAYSIZE(relative));
    for(WCHAR *p=relative;*p;++p) if(*p=='/') *p='\\';
    swprintf(path,ARRAYSIZE(path),LONG_DISCS L"\\extracting\\%ls",relative);
    if(file->directory) {
        if(!CreateDirectoryW(path,NULL) && GetLastError()!=ERROR_ALREADY_EXISTS) {
            snprintf(job->failure,sizeof(job->failure),"the folder %s could not be made (error %lu)",file->path,GetLastError());
            return 1;
        }
        return 0;
    }
    const WCHAR *name=wcsrchr(relative,'\\');
    lstrcpynW(job->current,name?name+1:relative,MAX_PATH);
    HANDLE out=CreateFileW(path,GENERIC_WRITE,0,NULL,CREATE_ALWAYS,FILE_ATTRIBUTE_NORMAL,NULL);
    if(out==INVALID_HANDLE_VALUE) {
        snprintf(job->failure,sizeof(job->failure),"%s could not be created (error %lu)",file->path,GetLastError());
        return 1;
    }
    int rc=0;
    for(uint64_t at=0;at<file->size;) {
        if(job->cancel) {rc=2;break;}
        size_t n=file->size-at<COPY_CHUNK?(size_t)(file->size-at):COPY_CHUNK;
        DWORD wrote=0;
        if(di_file_read(&job->image,file,at,job->buffer,n)) {
            snprintf(job->failure,sizeof(job->failure),"reading %s: %s",file->path,job->image.error);rc=1;break;
        }
        if(!WriteFile(out,job->buffer,(DWORD)n,&wrote,NULL) || wrote!=n) {
            DWORD error=GetLastError();
            snprintf(job->failure,sizeof(job->failure),"writing %s failed (error %lu%s)",file->path,error,
                     error==ERROR_DISK_FULL||error==ERROR_HANDLE_DISK_FULL?", the console's storage is full":"");
            rc=1;break;
        }
        at+=n;job->done_bytes+=n;
        PostMessageW(job->window,WM_PROGRESS,0,0);
    }
    if(!rc) set_time(out,file->mtime);
    CloseHandle(out);
    if(!rc) {++job->done_files;PostMessageW(job->window,WM_PROGRESS,0,0);}
    return rc;
}

static DWORD WINAPI extract(void *parameter)
{
    struct job *job=parameter;
    int rc=di_walk(&job->image,copy_entry,job);
    if(rc<0 && !job->failure[0]) snprintf(job->failure,sizeof(job->failure),"%s",job->image.error);
    PostMessageW(job->window,WM_FINISHED,(WPARAM)rc,0);
    return 0;
}

/* ---- the progress window --------------------------------------------------------------------- */

static HWND text_control,bar_control;
static struct job *running;
static int finished_rc;

static void show_progress(struct job *job)
{
    WCHAR text[512];
    unsigned percent=job->total_bytes?(unsigned)(job->done_bytes*1000/job->total_bytes):1000;
    swprintf(text,ARRAYSIZE(text),L"Copying the disc's files to drive " DRIVE L"\n%ls\n\n%u of %u files, %.1f of %.1f MB",
             job->current,job->done_files,job->total_files,job->done_bytes/1048576.0,job->total_bytes/1048576.0);
    SetWindowTextW(text_control,text);
    SendMessageW(bar_control,PBM_SETPOS,percent,0);
}

static LRESULT CALLBACK progress_proc(HWND window,UINT msg,WPARAM wparam,LPARAM lparam)
{
    switch(msg) {
    case WM_PROGRESS:
        if(running) show_progress(running);
        return 0;
    case WM_FINISHED:
        finished_rc=(int)wparam;
        DestroyWindow(window);
        return 0;
    case WM_COMMAND:
        if(LOWORD(wparam)==ID_CANCEL && running) {
            InterlockedExchange(&running->cancel,1);
            EnableWindow((HWND)lparam,FALSE);
            SetWindowTextW(text_control,L"Cancelling...");
        }
        return 0;
    case WM_CLOSE:
        if(running) InterlockedExchange(&running->cancel,1);
        return 0;
    case WM_DESTROY:
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcW(window,msg,wparam,lparam);
}

static int run_with_progress(struct job *job)
{
    INITCOMMONCONTROLSEX controls={sizeof(controls),ICC_PROGRESS_CLASS};
    InitCommonControlsEx(&controls);
    WNDCLASSW wc;memset(&wc,0,sizeof(wc));
    wc.lpfnWndProc=progress_proc;wc.hInstance=GetModuleHandleW(NULL);wc.lpszClassName=L"OrbisDiscImageProgress";
    wc.hCursor=LoadCursorW(NULL,(LPCWSTR)IDC_ARROW);wc.hbrBackground=(HBRUSH)(COLOR_BTNFACE+1);
    RegisterClassW(&wc);
    const int width=460,height=200;
    int x=(GetSystemMetrics(SM_CXSCREEN)-width)/2,y=(GetSystemMetrics(SM_CYSCREEN)-height)/2;
    HWND window=CreateWindowExW(WS_EX_DLGMODALFRAME|WS_EX_TOPMOST,wc.lpszClassName,TITLE,WS_CAPTION|WS_SYSMENU|WS_VISIBLE,
                                x,y,width,height,NULL,NULL,wc.hInstance,NULL);
    if(!window) {snprintf(job->failure,sizeof(job->failure),"no window (error %lu)",GetLastError());return 1;}
    HFONT font=(HFONT)GetStockObject(DEFAULT_GUI_FONT);
    text_control=CreateWindowExW(0,L"STATIC",L"",WS_CHILD|WS_VISIBLE,16,12,width-40,76,window,NULL,wc.hInstance,NULL);
    bar_control=CreateWindowExW(0,PROGRESS_CLASSW,NULL,WS_CHILD|WS_VISIBLE,16,94,width-40,20,window,NULL,wc.hInstance,NULL);
    HWND cancel=CreateWindowExW(0,L"BUTTON",L"Cancel",WS_CHILD|WS_VISIBLE|BS_PUSHBUTTON,width-116,124,84,26,window,
                                (HMENU)(INT_PTR)ID_CANCEL,wc.hInstance,NULL);
    SendMessageW(text_control,WM_SETFONT,(WPARAM)font,TRUE);
    SendMessageW(cancel,WM_SETFONT,(WPARAM)font,TRUE);
    SendMessageW(bar_control,PBM_SETRANGE32,0,1000);
    SetForegroundWindow(window);
    job->window=window;running=job;finished_rc=1;
    show_progress(job);
    HANDLE thread=CreateThread(NULL,0,extract,job,0,NULL);
    if(!thread) {DestroyWindow(window);snprintf(job->failure,sizeof(job->failure),"no thread (error %lu)",GetLastError());return 1;}
    MSG msg;
    while(GetMessageW(&msg,NULL,0,0)>0) {TranslateMessage(&msg);DispatchMessageW(&msg);}
    WaitForSingleObject(thread,INFINITE);
    CloseHandle(thread);
    running=NULL;
    return finished_rc;
}

/* ---- after mounting: the disc's own start, as AutoPlay offers it ------------------------------- */

static void offer_setup(const char *label)
{
    WCHAR open[MAX_PATH]=L"",program[MAX_PATH],arguments[MAX_PATH]=L"",wlabel[128],path[MAX_PATH];
    wide(label,wlabel,ARRAYSIZE(wlabel));
    GetPrivateProfileStringW(L"autorun",L"open",L"",open,ARRAYSIZE(open),DRIVE L"\\autorun.inf");
    if(open[0]) {
        const WCHAR *p=open,*end;
        while(*p==' ') ++p;
        if(*p=='"') {end=wcschr(++p,'"');if(!end) end=p+wcslen(p);}
        else {end=p;while(*end && *end!=' ') ++end;}
        lstrcpynW(program,p,(int)(end-p)+1);
        if(*end=='"') ++end;
        while(*end==' ') ++end;
        lstrcpynW(arguments,end,MAX_PATH);
    }
    else {
        static const WCHAR *const names[]={L"setup.exe",L"install.exe",L"autorun.exe"};
        program[0]=0;
        for(unsigned i=0;i<ARRAYSIZE(names) && !program[0];++i) {
            swprintf(path,MAX_PATH,DRIVE L"\\%ls",names[i]);
            if(exists(path)) lstrcpynW(program,names[i],MAX_PATH);
        }
    }
    if(!program[0]) {
        message(MB_OK|MB_ICONINFORMATION,L"\"%ls\" is now drive " DRIVE L".\n\nIt has no setup program to start. "
                L"Open drive " DRIVE L" in File Manager to see its files.",wlabel);
        return;
    }
    if(program[1]!=':' && program[0]!='\\') {swprintf(path,MAX_PATH,DRIVE L"\\%ls",program);lstrcpynW(program,path,MAX_PATH);}
    if(message(MB_YESNO|MB_ICONQUESTION,L"\"%ls\" is now drive " DRIVE L".\n\nStart its setup program (%ls) now?",
               wlabel,program)!=IDYES) return;
    HINSTANCE started=ShellExecuteW(NULL,L"open",program,arguments[0]?arguments:NULL,DRIVE L"\\",SW_SHOWNORMAL);
    char program8[MAX_PATH*3];utf8(program,program8,sizeof(program8));
    say("PWDISCIMG setup program=%s started=%d",program8,(INT_PTR)started>32);
    if((INT_PTR)started<=32) message(MB_OK|MB_ICONERROR,L"%ls could not be started (error %d).",program,(int)(INT_PTR)started);
}

/* ---- mounting -------------------------------------------------------------------------------- */

static int choose_image(WCHAR *path)
{
    OPENFILENAMEW ofn;memset(&ofn,0,sizeof(ofn));
    path[0]=0;
    ofn.lStructSize=sizeof(ofn);
    ofn.lpstrFilter=L"Disc images (*.iso)\0*.iso\0All files (*.*)\0*.*\0";
    ofn.lpstrFile=path;ofn.nMaxFile=MAX_PATH;
    ofn.lpstrTitle=L"Mount a disc image";
    ofn.Flags=OFN_FILEMUSTEXIST|OFN_HIDEREADONLY|OFN_ENABLESIZING;
    return GetOpenFileNameW(&ofn);
}

static int mount(const WCHAR *image_path)
{
    char image8[MAX_PATH*3];
    utf8(image_path,image8,sizeof(image8));
    struct job *job=calloc(1,sizeof(*job));
    if(!job) return 1;
    lstrcpynW(job->image_path,image_path,MAX_PATH);
    job->source.file=CreateFileW(image_path,GENERIC_READ,FILE_SHARE_READ,NULL,OPEN_EXISTING,FILE_FLAG_SEQUENTIAL_SCAN,NULL);
    if(job->source.file==INVALID_HANDLE_VALUE) {
        message(MB_OK|MB_ICONERROR,L"%ls could not be opened (error %lu).",image_path,GetLastError());
        free(job);return 1;
    }
    LARGE_INTEGER size;
    if(!GetFileSizeEx(job->source.file,&size)) size.QuadPart=0;
    if(di_open(&job->image,read_image,&job->source,(uint64_t)size.QuadPart)) {
        say("PWDISCIMG open image=%s refused=%s",image8,job->image.error);
        WCHAR why[256];wide(job->image.error,why,ARRAYSIZE(why));
        message(MB_OK|MB_ICONERROR,L"%ls can't be mounted:\n\n%ls.",image_path,why);
        CloseHandle(job->source.file);free(job);return 1;
    }
    if(di_walk(&job->image,count_entry,job)) {
        say("PWDISCIMG list image=%s failed=%s",image8,job->image.error);
        WCHAR why[256];wide(job->image.error,why,ARRAYSIZE(why));
        message(MB_OK|MB_ICONERROR,L"%ls can't be mounted:\n\n%ls.",image_path,why);
        di_close(&job->image);CloseHandle(job->source.file);free(job);return 1;
    }
    say("PWDISCIMG open image=%s fs=%s label=%s serial=%08x files=%u folders=%u bytes=%llu",image8,
        job->image.fs==DI_FS_UDF?"udf":job->image.fs==DI_FS_JOLIET?"joliet":"iso9660",job->image.label,job->image.serial,
        job->total_files,job->folders,(unsigned long long)job->total_bytes);
    WCHAR label[128];wide(job->image.label[0]?job->image.label:"(no label)",label,ARRAYSIZE(label));

    struct mounted old;read_mounted(&old);
    if(old.present) {
        WCHAR old_label[128];wide(old.label[0]?old.label:"(no label)",old_label,ARRAYSIZE(old_label));
        if(message(MB_YESNO|MB_ICONQUESTION,L"Drive " DRIVE L" holds \"%ls\".\n\nEject it and mount \"%ls\" instead?",
                   old_label,label)!=IDYES) {
            di_close(&job->image);CloseHandle(job->source.file);free(job);return 0;
        }
    }
    CreateDirectoryW(L"Z:\\orbisdesk",NULL);
    CreateDirectoryW(DISCS,NULL);
    /* the space the copy takes, when the console reports it (it may not: 0 counts, W218) */
    ULARGE_INTEGER available,total,free_bytes;
    if(GetDiskFreeSpaceExW(DISCS L"\\",&available,&total,&free_bytes) && total.QuadPart &&
       available.QuadPart<job->total_bytes+(64ull<<20)) {
        message(MB_OK|MB_ICONERROR,L"\"%ls\" needs %.1f GB free to be mounted; the console has %.1f GB free.",
                label,job->total_bytes/1073741824.0,available.QuadPart/1073741824.0);
        di_close(&job->image);CloseHandle(job->source.file);free(job);return 1;
    }
    if(old.present) eject();
    remove_tree(LONG_DISCS L"\\extracting");   /* left by a copy that did not finish */
    remove_tree(LONG_DISCS L"\\ejecting");
    if(!CreateDirectoryW(LONG_DISCS L"\\extracting",NULL)) {
        message(MB_OK|MB_ICONERROR,L"The folder for the disc's files could not be made (error %lu).",GetLastError());
        di_close(&job->image);CloseHandle(job->source.file);free(job);return 1;
    }
    job->buffer=malloc(COPY_CHUNK);
    DWORD started=GetTickCount();
    int rc=job->buffer?run_with_progress(job):1;
    if(!job->buffer) snprintf(job->failure,sizeof(job->failure),"out of memory");
    unsigned seconds=(GetTickCount()-started)/1000;
    if(rc) {
        say("PWDISCIMG copy image=%s %s files=%u bytes=%llu seconds=%u why=%s",image8,rc==2?"cancelled":"failed",
            job->done_files,(unsigned long long)job->done_bytes,seconds,job->failure);
        remove_tree(LONG_DISCS L"\\extracting");
        if(rc!=2) {
            WCHAR why[600];wide(job->failure,why,ARRAYSIZE(why));
            message(MB_OK|MB_ICONERROR,L"\"%ls\" could not be mounted: %ls.",label,why);
        }
        free(job->buffer);di_close(&job->image);CloseHandle(job->source.file);free(job);return 1;
    }
    /* the description first, then the drive appears whole */
    char text[2048];
    int n=snprintf(text,sizeof(text),"label=%s\nserial=%08x\nfs=%s\nimage=%s\n",job->image.label,job->image.serial,
                   di_fs_name(job->image.fs),image8);
    HANDLE file=CreateFileW(DISCS L"\\mounted.txt",GENERIC_WRITE,0,NULL,CREATE_ALWAYS,FILE_ATTRIBUTE_NORMAL,NULL);
    DWORD wrote=0;
    if(file!=INVALID_HANDLE_VALUE) {WriteFile(file,text,(DWORD)n,&wrote,NULL);CloseHandle(file);}
    BOOL moved=MoveFileW(LONG_DISCS L"\\extracting",LONG_DISCS L"\\mounted");
    say("PWDISCIMG mounted image=%s drive=M: files=%u bytes=%llu seconds=%u renamed=%d error=%lu",image8,job->done_files,
        (unsigned long long)job->done_bytes,seconds,moved,moved?0:GetLastError());
    char label8[128];snprintf(label8,sizeof(label8),"%s",job->image.label[0]?job->image.label:"(no label)");
    free(job->buffer);di_close(&job->image);CloseHandle(job->source.file);free(job);
    if(!moved) {
        DeleteFileW(DISCS L"\\mounted.txt");
        remove_tree(LONG_DISCS L"\\extracting");
        message(MB_OK|MB_ICONERROR,L"The disc's files were copied but drive " DRIVE L" could not be made (error %lu).",GetLastError());
        return 1;
    }
    offer_setup(label8);
    return 0;
}

/* ---- arguments ------------------------------------------------------------------------------- */

/* this program's arguments, from GetCommandLineW without its name (see the top of the file) */
static const WCHAR *own_arguments(void)
{
    const WCHAR *line=GetCommandLineW();
    if(!line) return L"";
    while(*line==' ' || *line=='\t') ++line;
    if(*line=='"') {const WCHAR *end=wcschr(line+1,'"');line=end?end+1:line+wcslen(line);}
    else while(*line && *line!=' ' && *line!='\t') ++line;
    while(*line==' ' || *line=='\t') ++line;
    return line;
}

int WINAPI WinMain(HINSTANCE instance,HINSTANCE previous,LPSTR runtime_command,int show)
{
    (void)instance;(void)previous;(void)runtime_command;(void)show;
    WCHAR argument[MAX_PATH*2];
    lstrcpynW(argument,own_arguments(),ARRAYSIZE(argument));
    size_t n=wcslen(argument);
    while(n && (argument[n-1]==' ' || argument[n-1]=='\t')) argument[--n]=0;
    if(argument[0]=='"') {memmove(argument,argument+1,n*sizeof(WCHAR));n=wcslen(argument);if(n && argument[n-1]=='"') argument[--n]=0;}
    CreateDirectoryW(L"Z:\\orbisdesk",NULL);
    CreateDirectoryW(DISCS,NULL);
    if(!wcsicmp(argument,L"/eject") || !wcsicmp(argument,L"--eject")) {
        struct mounted m;read_mounted(&m);
        if(!m.present) {message(MB_OK|MB_ICONINFORMATION,L"No disc image is mounted.");return 0;}
        WCHAR label[128];wide(m.label[0]?m.label:"(no label)",label,ARRAYSIZE(label));
        if(message(MB_YESNO|MB_ICONQUESTION,L"Eject \"%ls\" from drive " DRIVE L"?\n\nIts copied files are deleted; "
                   L"the image file itself is kept.",label)!=IDYES) return 0;
        if(eject()) {message(MB_OK|MB_ICONERROR,L"Drive " DRIVE L" could not be ejected. Close the programs using it and try again.");return 1;}
        return 0;
    }
    if(!argument[0] && !choose_image(argument)) return 0;
    return mount(argument);
}
