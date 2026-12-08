/* SPDX-License-Identifier: LGPL-2.1-or-later */
/* The DLL override presets and "name=order;..." list helpers, in plain C: winecfg and Explorer's registry worker
 * (through pw_dll_presets.h) and the in-game menu's DLL OVERRIDES screen (native/hw_overlay.c) share them. */
#ifndef PW_DLL_PRESET_TABLE_H
#define PW_DLL_PRESET_TABLE_H
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

struct pw_dll_preset {const char *id,*label,*value;};
/* Overrides in "name=order;..." form; "wine" (no overrides) is always first */
static const struct pw_dll_preset pw_dll_preset_table[]={
    {"wine","Wine defaults",""},
    {"d3d8","DXVK D3D8","d3d8=native"},
    {"d3d9","DXVK D3D9","d3d9=native"},
    {"d3d9dxgi","DXVK D3D9 + builtin DXGI","d3d9=native;dxgi=builtin"},
    {"d3d9wine","Wine builtin D3D9","d3d9=builtin"},
    {"d3d11","DXVK D3D11","d3d10core=native;d3d11=native;dxgi=native"},
    {"d3d12","VKD3D-Proton D3D12","d3d12=native,builtin;d3d12core=native,builtin"},
    {"ddraw","Hardware DirectDraw","ddraw=native"},
    {"dinput","OrbisDesk DirectInput","dinput=native,builtin"},
    {"opengl","Native OpenGL provider","opengl32=native"},
    {"dinput8","Native DInput8 first","dinput8=native,builtin"},
};
enum {PW_DLL_PRESETS=sizeof(pw_dll_preset_table)/sizeof(pw_dll_preset_table[0])};

static inline const struct pw_dll_preset *pw_dll_preset_find(const char *id)
{
    for(unsigned i=0;i<PW_DLL_PRESETS;i++)if(!strcmp(pw_dll_preset_table[i].id,id))return &pw_dll_preset_table[i];
    return NULL;
}
/* d3d8 and d3d9 belong to RENDERER (and winecfg's d3d8/d3d9 presets), not to the overlay's DLL OVERRIDES */
static inline int pw_dll_renderer_name(const char *name)
{
    return !strcmp(name,"d3d8")||!strcmp(name,"d3d9");
}

/* Two "name=order;..." lists with the same pairs, in any order and case */
#if defined(_WIN32)
#define PW_DLL_CDECL __cdecl
#else
#define PW_DLL_CDECL
#endif
static int PW_DLL_CDECL pw_dll_pair_compare(const void *a,const void *b){return strcmp(*(const char *const *)a,*(const char *const *)b);}
static inline unsigned pw_dll_split_pairs(char *text,char **pairs,unsigned max)
{
    unsigned count=0;
    for(char *cursor=text;*cursor&&count<max;){
        char *end=strchr(cursor,';');if(end)*end=0;
        for(char *c=cursor;*c;c++)if(*c>='A'&&*c<='Z')*c=(char)(*c-'A'+'a');
        pairs[count++]=cursor;
        if(!end)break;
        cursor=end+1;
    }
    qsort(pairs,count,sizeof(*pairs),pw_dll_pair_compare);
    return count;
}
static inline int pw_dll_same_pairs(const char *a,const char *b)
{
    char left[2048],right[2048],*lp[32],*rp[32];unsigned n,m,i;
    snprintf(left,sizeof(left),"%s",a);snprintf(right,sizeof(right),"%s",b);
    n=pw_dll_split_pairs(left,lp,32);m=pw_dll_split_pairs(right,rp,32);
    if(n!=m)return 0;
    for(i=0;i<n;i++)if(strcmp(lp[i],rp[i]))return 0;
    return 1;
}
#endif
