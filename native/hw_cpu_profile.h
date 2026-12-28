/* SPDX-License-Identifier: MIT */
#ifndef HW_CPU_PROFILE_H
#define HW_CPU_PROFILE_H
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#define HW_CPU_PROFILE_FILE "/data/orbisdesk/cpu-profile.txt"
/* One ASCII executable basename, optionally followed by LF/CRLF. No paths or
 * wildcard matching. Absence, off and malformed files do not enable profiling. */
static int hw_cpu_profile_lower(int c) {return c>='A'&&c<='Z'?c+32:c;}
static int hw_cpu_profile_equal(const char *a,const char *b)
{
    for(;*a&&*b;a++,b++) if(hw_cpu_profile_lower((unsigned char)*a)!=hw_cpu_profile_lower((unsigned char)*b)) return 0;
    return !*a&&!*b;
}
static int hw_cpu_profile_select(const char *data,size_t size,const char *program,int native,uint64_t hz,char *tsc,size_t capacity)
{
    char target[128];size_t n=size;
    if(!data||!size||size>=sizeof(target)) return 0;
    if(n&&data[n-1]=='\n') {n--;if(n&&data[n-1]=='\r')n--;}
    if(!n) return 0;
    for(size_t i=0;i<n;i++) {
        unsigned char c=(unsigned char)data[i];
        if(!((c>='a'&&c<='z')||(c>='A'&&c<='Z')||(c>='0'&&c<='9')||c=='_'||c=='-'||c=='.'||c==' ')) return 0;
    }
    memcpy(target,data,n);target[n]=0;
    if(hw_cpu_profile_equal(target,"off")) return 0;
    if(n<=4||!hw_cpu_profile_equal(target+n-4,".exe"))return 0;
    const char *base=program;
    for(const char *p=program;*p;p++)if(*p=='/'||*p=='\\')base=p+1;
    if(!native||!hz||!hw_cpu_profile_equal(target,base)) return 0;
    int length=snprintf(tsc,capacity,"--env=PW_QPC_TSC_HZ=%llu",(unsigned long long)hz);
    return length>0&&(size_t)length<capacity;
}
#endif
