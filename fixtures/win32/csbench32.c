/* SPDX-License-Identifier: LGPL-2.1-or-later */
#define _WIN32_WINNT 0x0600
#define COBJMACROS
#include <windows.h>
#include <d3d9.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "syncbench_cpu.h"
#define SAMPLES 48
#define DRAWS 256
struct vertex {float x,y,z,w;DWORD color;};
static const struct vertex vertices[]={{-.5f,-.5f,0,1,0xffff0000},{63.5f,-.5f,0,1,0xffff0000},{-.5f,63.5f,0,1,0xffff0000}};
struct graphics {IDirect3DDevice9 *dev;IDirect3DSurface9 *target,*read;IDirect3DVertexBuffer9 *vb;HANDLE start;unsigned kind,worker;int ok;double enqueue[SAMPLES],complete[SAMPLES];LARGE_INTEGER hz;};
static double elapsed(LARGE_INTEGER a,LARGE_INTEGER b,LARGE_INTEGER hz){return (b.QuadPart-a.QuadPart)*1e6/(double)hz.QuadPart;}
static int flush_path(const char *path)
{HANDLE f=CreateFileA(path,GENERIC_WRITE,FILE_SHARE_READ,NULL,OPEN_EXISTING,0,NULL);if(f==INVALID_HANDLE_VALUE)return 0;int ok=FlushFileBuffers(f);if(!CloseHandle(f))ok=0;return ok;}
static int pixels(struct graphics *g)
{
    if(FAILED(IDirect3DDevice9_GetRenderTargetData(g->dev,g->target,g->read)))return 0;
    D3DLOCKED_RECT r;if(FAILED(IDirect3DSurface9_LockRect(g->read,&r,NULL,D3DLOCK_READONLY)))return 0;
    DWORD red=*(DWORD *)((char*)r.pBits+8*r.Pitch+8*4),blue=*(DWORD *)((char*)r.pBits+56*r.Pitch+56*4);
    int ok=(red&0xffffff)==0xff0000&&(blue&0xffffff)==0x0000ff;
    if(FAILED(IDirect3DSurface9_UnlockRect(g->read)))ok=0;return ok;
}
static DWORD WINAPI graphics_run(void *arg)
{
    struct graphics *g=arg;g->ok=0;if(WaitForSingleObject(g->start,10000)!=WAIT_OBJECT_0)return 1;
    for(unsigned sample=0;sample<SAMPLES+8;sample++){
        LARGE_INTEGER a,b,c;QueryPerformanceCounter(&a);
        if(FAILED(IDirect3DDevice9_Clear(g->dev,0,NULL,D3DCLEAR_TARGET,0xff0000ff,1,0))||FAILED(IDirect3DDevice9_BeginScene(g->dev)))return 2;
        for(unsigned i=0;i<DRAWS;i++){
            HRESULT hr;
            if(g->kind==3&&!(i%16)){
                IDirect3DTexture9 *texture=NULL;
                hr=IDirect3DDevice9_CreateTexture(g->dev,64+(i%3)*16,64,1,0,D3DFMT_A8R8G8B8,D3DPOOL_DEFAULT,&texture,NULL);
                if(FAILED(hr))return 11;IDirect3DTexture9_Release(texture);
            }
            if(g->kind==4){
                D3DVIEWPORT9 vp={(i&1)?0:16,0,64,64,0,1};
                if(FAILED(IDirect3DDevice9_SetViewport(g->dev,&vp)))return 12;
                if(!(i%64)){
                    IDirect3DQuery9 *query=NULL;
                    if(FAILED(IDirect3DDevice9_CreateQuery(g->dev,D3DQUERYTYPE_EVENT,&query)))return 13;
                    if(FAILED(IDirect3DQuery9_Issue(query,D3DISSUE_END))){IDirect3DQuery9_Release(query);return 14;}
                    DWORD started=GetTickCount();BOOL value=FALSE;
                    do{hr=IDirect3DQuery9_GetData(query,&value,sizeof(value),D3DGETDATA_FLUSH);if(hr==S_FALSE)Sleep(0);}while(hr==S_FALSE&&GetTickCount()-started<10000);
                    IDirect3DQuery9_Release(query);if(hr!=S_OK||!value)return 15;
                }
            }
            if(g->kind==1){void *p=NULL;hr=IDirect3DVertexBuffer9_Lock(g->vb,0,sizeof(vertices),&p,D3DLOCK_DISCARD);if(FAILED(hr))return 3;memcpy(p,vertices,sizeof(vertices));if(FAILED(IDirect3DVertexBuffer9_Unlock(g->vb)))return 4;
                hr=IDirect3DDevice9_DrawPrimitive(g->dev,D3DPT_TRIANGLELIST,0,1);
            }else hr=IDirect3DDevice9_DrawPrimitiveUP(g->dev,D3DPT_TRIANGLELIST,1,vertices,sizeof(struct vertex));
            if(FAILED(hr))return 5;
        }
        if(FAILED(IDirect3DDevice9_EndScene(g->dev)))return 6;QueryPerformanceCounter(&b);
        if(!pixels(g))return 7;QueryPerformanceCounter(&c);
        if(sample>=8){g->enqueue[sample-8]=elapsed(a,b,g->hz);g->complete[sample-8]=elapsed(a,c,g->hz);}
    }
    g->ok=1;return 0;
}
static int graphics_setup(struct graphics *g,IDirect3D9 *api,HWND window,unsigned kind,unsigned worker,HANDLE start)
{
    memset(g,0,sizeof(*g));g->kind=kind;g->worker=worker;g->start=start;QueryPerformanceFrequency(&g->hz);
    D3DPRESENT_PARAMETERS pp={0};pp.Windowed=TRUE;pp.SwapEffect=D3DSWAPEFFECT_DISCARD;pp.hDeviceWindow=window;pp.BackBufferWidth=64;pp.BackBufferHeight=64;pp.BackBufferFormat=D3DFMT_X8R8G8B8;pp.PresentationInterval=D3DPRESENT_INTERVAL_IMMEDIATE;
    if(FAILED(IDirect3D9_CreateDevice(api,D3DADAPTER_DEFAULT,D3DDEVTYPE_HAL,window,D3DCREATE_SOFTWARE_VERTEXPROCESSING|D3DCREATE_MULTITHREADED,&pp,&g->dev)))return 0;
    if(FAILED(IDirect3DDevice9_CreateRenderTarget(g->dev,64,64,D3DFMT_A8R8G8B8,D3DMULTISAMPLE_NONE,0,FALSE,&g->target,NULL))||FAILED(IDirect3DDevice9_CreateOffscreenPlainSurface(g->dev,64,64,D3DFMT_A8R8G8B8,D3DPOOL_SYSTEMMEM,&g->read,NULL)))return 0;
    if(FAILED(IDirect3DDevice9_SetRenderTarget(g->dev,0,g->target))||FAILED(IDirect3DDevice9_SetFVF(g->dev,D3DFVF_XYZRHW|D3DFVF_DIFFUSE))||FAILED(IDirect3DDevice9_SetRenderState(g->dev,D3DRS_LIGHTING,FALSE))||FAILED(IDirect3DDevice9_SetRenderState(g->dev,D3DRS_CULLMODE,D3DCULL_NONE))||FAILED(IDirect3DDevice9_SetRenderState(g->dev,D3DRS_ZENABLE,FALSE)))return 0;
    D3DVIEWPORT9 vp={0,0,64,64,0,1};if(FAILED(IDirect3DDevice9_SetViewport(g->dev,&vp)))return 0;
    if(kind==1&&(FAILED(IDirect3DDevice9_CreateVertexBuffer(g->dev,sizeof(vertices),D3DUSAGE_DYNAMIC|D3DUSAGE_WRITEONLY,D3DFVF_XYZRHW|D3DFVF_DIFFUSE,D3DPOOL_DEFAULT,&g->vb,NULL))||FAILED(IDirect3DDevice9_SetStreamSource(g->dev,0,g->vb,0,sizeof(struct vertex)))))return 0;
    return 1;
}
static void graphics_free(struct graphics *g)
{if(g->vb)IDirect3DVertexBuffer9_Release(g->vb);if(g->read)IDirect3DSurface9_Release(g->read);if(g->target)IDirect3DSurface9_Release(g->target);if(g->dev)IDirect3DDevice9_Release(g->dev);}
static int graphics_suite(FILE *out)
{
    HWND window=CreateWindowA("STATIC","OrbisDesk parallel benchmark",WS_OVERLAPPEDWINDOW,0,0,320,180,NULL,NULL,GetModuleHandleA(NULL),NULL);if(!window)return 0;
    IDirect3D9 *api=Direct3DCreate9(D3D_SDK_VERSION);if(!api){DestroyWindow(window);return 0;}
    const char *names[]={"d3d9_draw","d3d9_dynamic","d3d9_fanout2","d3d9_formats","d3d9_query_state"};int ok=1;
    for(unsigned kind=0;kind<5&&ok;kind++){
        struct graphics g[2]={{0}};HANDLE threads[2]={0};HANDLE start=CreateEventA(NULL,TRUE,FALSE,NULL);unsigned count=kind==2?2:1;
        if(!start){ok=0;break;}
        for(unsigned i=0;i<count&&ok;i++){ok=graphics_setup(&g[i],api,window,kind,i,start);if(ok){threads[i]=CreateThread(NULL,0,graphics_run,&g[i],0,NULL);ok=threads[i]!=NULL;}}
        SetEvent(start);
        for(unsigned i=0;i<count;i++)if(threads[i]){DWORD code=99;if(WaitForSingleObject(threads[i],120000)!=WAIT_OBJECT_0)ExitProcess(124);if(!GetExitCodeThread(threads[i],&code)||code||!g[i].ok)ok=0;CloseHandle(threads[i]);}
        if(ok)for(unsigned i=0;i<count;i++)for(unsigned s=0;s<SAMPLES;s++)fprintf(out,"%s,%u,%u,%u,%.6f,%.6f\n",names[kind],i,s,DRAWS,g[i].enqueue[s],g[i].complete[s]);
        for(unsigned i=0;i<count;i++)graphics_free(&g[i]);CloseHandle(start);
    }
    IDirect3D9_Release(api);DestroyWindow(window);return ok;
}
static int cs_main(int argc,char **argv)
{
    const char *session=NULL;unsigned step=999,flags=99,trace=99,reference=0;
    for(int i=1;i<argc;i++){if(!strcmp(argv[i],"--reference")){reference=1;continue;}if(i+1>=argc)return 2;const char *key=argv[i],*v=argv[++i];
        if(!strcmp(key,"--session")){if(!csb_id(v))return 2;session=v;}
        else if(!strcmp(key,"--step")){if(!csb_uint(v,&step,143))return 2;}
        else if(!strcmp(key,"--cs-flags")){if(!csb_uint(v,&flags,15))return 2;}
        else if(!strcmp(key,"--cs-trace")){if(!csb_uint(v,&trace,1))return 2;}
        else return 2;
    }
    if(!session||step>143||flags>15||trace>1)return 2;
    char env[16]={0};unsigned cpu_flags=flags&1?7:3;
    if(!reference){
        const char *keys[]={"PW_CPU_SYNC_FLAGS","PW_PARALLEL_FLAGS","PW_CS_CODEC_FIXED","PW_CS_FORMAT_CACHE","PW_CS_WEAK_FLUSH","PW_CS_TRACE"};
        unsigned values[]={cpu_flags,3,!!(flags&2),!!(flags&4),!!(flags&8),trace};
        for(unsigned i=0;i<6;i++){DWORD n=GetEnvironmentVariableA(keys[i],env,sizeof(env));unsigned actual=99;if(!n||n>=sizeof(env)||!csb_uint(env,&actual,7)||actual!=values[i])return 3;}
    }
    char cpu_text[4];snprintf(cpu_text,sizeof(cpu_text),"%u",cpu_flags);
    char step_text[16];snprintf(step_text,sizeof(step_text),"%u",step);
    char *args[]={argv[0],"--session",(char*)session,"--step",step_text,"--expected-flags",cpu_text,"--warmup-ms","100","--measure-ms","500","--output-dir","C:\\orbis\\cs-benchmark","--reference"};
    if(csb_main(reference?14:13,args))return 4;
    char base[MAX_PATH],path[MAX_PATH];snprintf(base,sizeof(base),"C:\\orbis\\cs-benchmark\\%s-s%02u",session,step);
    const char *extensions[]={"csv","log","done"};for(unsigned i=0;i<3;i++){snprintf(path,sizeof(path),"%s.%s",base,extensions[i]);if(!flush_path(path))return 5;}
    snprintf(path,sizeof(path),"%s.graphics.csv",base);FILE *out=csb_new(path);if(!out)return 6;
    fputs("case,worker,sample,draws,enqueue_us,complete_us\n",out);int ok=graphics_suite(out);if(ferror(out)||fclose(out))ok=0;if(!ok||!flush_path(path))return 7;
    /* Never create the boot controller's pass marker for a host reference run. */
    snprintf(path,sizeof(path),"%s.%s",base,reference?"reference":"complete");HANDLE file=CreateFileA(path,GENERIC_WRITE,0,NULL,CREATE_NEW,FILE_FLAG_WRITE_THROUGH,NULL);if(file==INVALID_HANDLE_VALUE)return 8;
    char marker[256];int n=snprintf(marker,sizeof(marker),"schema=1\nsession=%s\nstep=%u\nflags=%u\ncpu_flags=%u\ntrace=%u\nstatus=pass\n",session,step,flags,cpu_flags,trace);DWORD written=0;
    ok=WriteFile(file,marker,n,&written,NULL)&&written==(DWORD)n&&FlushFileBuffers(file);if(!CloseHandle(file))ok=0;return ok?0:9;
}
int main(int argc,char **argv)
{
    HANDLE done=CreateEventA(NULL,TRUE,FALSE,NULL),watch=done?CreateThread(NULL,0,csb_watchdog,done,0,NULL):NULL;
    if(!watch){if(done)CloseHandle(done);return 10;}
    int result=cs_main(argc,argv);SetEvent(done);WaitForSingleObject(watch,5000);CloseHandle(watch);CloseHandle(done);return result;
}
