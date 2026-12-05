#define _WIN32_WINNT 0x0601
#include <windows.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#define STATUS_SUCCESS ((LONG)0)
#define STATUS_NOT_SUPPORTED ((LONG)0xc00000bb)
/* This pinned MinGW header predates the named byte in the same ABI slot. */
#define EfficiencyClass Reserved[0]
static SYSTEM_LOGICAL_PROCESSOR_INFORMATION *logical_proc_info;
static unsigned int logical_proc_info_len,logical_proc_info_alloc_len;
static SYSTEM_LOGICAL_PROCESSOR_INFORMATION_EX *logical_proc_info_ex;
static unsigned int logical_proc_info_ex_size,logical_proc_info_ex_alloc_size;
static ULONG_PTR system_cpu_mask;
static unsigned int *performance_cores,performance_cores_capacity;
static struct { unsigned int NumberOfProcessors; } test_peb;
#define peb (&test_peb)
static int mode;
static void do_cpuid(unsigned int leaf,unsigned int sub,unsigned int *r)
{
 memset(r,0,16);
 if(leaf==0){r[0]=1;r[1]=0x68747541;r[3]=0x69746e65;r[2]=mode==1?0:0x444d4163;}
 if(leaf==1){r[0]=(7<<20)|(15<<8);r[1]=(mode==2?16:8)<<16;}
 if(leaf==0x80000000)r[0]=0x8000001d;
 if(leaf==0x80000008)r[2]=7;
 if(leaf==0x8000001d && sub<3){r[0]=(sub==0?1:sub==1?2:3)|((sub==2?2:1)<<5)|((sub==2?3:0)<<14);r[1]=((sub==2?15:1)<<22)|63;r[2]=sub==2?2047:255;if(mode==3)r[0]=(r[0]&~31)|4;if(mode==4)r[2]=0xffffffff;}
}
#include "topology-under-test.h"
static void reset(void)
{
 free(logical_proc_info);free(logical_proc_info_ex);logical_proc_info=NULL;logical_proc_info_ex=NULL;
 logical_proc_info_len=logical_proc_info_alloc_len=logical_proc_info_ex_size=logical_proc_info_ex_alloc_size=0;system_cpu_mask=0;
}
#define CHECK(x) do {if(!(x)){printf("FAIL line=%d %s\n",__LINE__,#x);return 1;}}while(0)
int main(void)
{
 unsigned int cores=0,caches=0,l2=0,ex_cores=0,groups=0,offset=0;ULONG_PTR mask=0;
 test_peb.NumberOfProcessors=6;CHECK(create_logical_proc_info()==STATUS_SUCCESS);CHECK(logical_proc_info_len==22);CHECK(system_cpu_mask==63);
 for(unsigned i=0;i<logical_proc_info_len;i++){
  SYSTEM_LOGICAL_PROCESSOR_INFORMATION *p=&logical_proc_info[i];
  if(p->Relationship==RelationProcessorCore){CHECK(p->ProcessorMask==((ULONG_PTR)1<<cores));CHECK(!p->ProcessorCore.Flags);mask|=p->ProcessorMask;cores++;}
  if(p->Relationship==RelationProcessorPackage || p->Relationship==RelationNumaNode)CHECK(p->ProcessorMask==63);
  if(p->Relationship==RelationCache){caches++;CHECK(p->Cache.LineSize==64);if(p->Cache.Level==2){CHECK(p->ProcessorMask==(l2?48:15));CHECK(p->Cache.Size==2097152);CHECK(p->Cache.Type==CacheUnified);l2++;}else CHECK(p->Cache.Size==32768);}
 }
 CHECK(cores==6 && mask==63 && caches==14 && l2==2);
 while(offset<logical_proc_info_ex_size){SYSTEM_LOGICAL_PROCESSOR_INFORMATION_EX *p=(void*)((char*)logical_proc_info_ex+offset);CHECK(p->Size>=8 && p->Size<=logical_proc_info_ex_size-offset);if(p->Relationship==RelationProcessorCore)ex_cores++;if(p->Relationship==RelationGroup){groups++;CHECK(p->Group.GroupInfo[0].ActiveProcessorCount==6);CHECK(p->Group.GroupInfo[0].ActiveProcessorMask==63);}offset+=p->Size;}
 CHECK(ex_cores==6 && groups==1 && offset==logical_proc_info_ex_size);reset();
 for(mode=1;mode<=4;mode++){CHECK(create_logical_proc_info()==STATUS_NOT_SUPPORTED);CHECK(!logical_proc_info_len && !logical_proc_info_ex_size);reset();}
 mode=0;test_peb.NumberOfProcessors=0;CHECK(create_logical_proc_info()==STATUS_NOT_SUPPORTED);test_peb.NumberOfProcessors=9;CHECK(create_logical_proc_info()==STATUS_NOT_SUPPORTED);reset();
 test_peb.NumberOfProcessors=8;CHECK(create_logical_proc_info()==STATUS_SUCCESS);CHECK(system_cpu_mask==255);reset();
 puts("OK topology records/cache sharing/ABI/unsupported inputs");return 0;
}
