#!/usr/bin/env python3
# SPDX-License-Identifier: Zlib
"""Exercise actual adapted format query and flush tracker with a fake driver."""
import argparse,importlib.util,subprocess,tempfile,shutil,sys
from pathlib import Path
ROOT=Path(__file__).resolve().parents[1];sys.path.insert(0,str(ROOT/'tools'))
from dxvk_parallel import patch as parallel
from dxvk_cs_experiments import patch
TYPES=r'''
#include <cassert>
#include <atomic>
#include <cstdint>
#include <optional>
#include <mutex>
#include <thread>
#include <utility>
#include <vector>
#include <string>
#include <algorithm>
#include "pw_cs_format_cache.h"
namespace dxvk {
using VkResult=int;
enum {VK_SUCCESS=0,VK_ERROR_FORMAT_NOT_SUPPORTED=-11,VK_ERROR_OUT_OF_HOST_MEMORY=-1,
 VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_EXTERNAL_IMAGE_FORMAT_INFO=1,VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_IMAGE_FORMAT_INFO_2=2,
 VK_STRUCTURE_TYPE_EXTERNAL_IMAGE_FORMAT_PROPERTIES=3,VK_STRUCTURE_TYPE_IMAGE_FORMAT_PROPERTIES_2=4};
struct Extent {uint32_t width,height,depth;};
struct VkPhysicalDeviceExternalImageFormatInfo {unsigned sType;void *pNext;uint32_t handleType;};
struct VkPhysicalDeviceImageFormatInfo2 {unsigned sType;void *pNext;uint32_t format,type,tiling,usage,flags;};
struct VkExternalImageFormatProperties {unsigned sType;void *pNext;struct {uint32_t externalMemoryFeatures;} externalMemoryProperties;};
struct VkImageFormatProperties2 {unsigned sType;void *pNext;struct {Extent maxExtent;uint32_t maxMipLevels,maxArrayLayers,sampleCounts;uint64_t maxResourceSize;} imageFormatProperties;};
struct DxvkFormatQuery {uint32_t format,type,tiling,usage,flags,handleType;};
struct DxvkFormatLimits {Extent maxExtent;uint32_t maxMipLevels,maxArrayLayers,sampleCounts;uint64_t maxResourceSize;uint32_t externalFeatures;};
struct Driver {
 std::atomic<unsigned> calls{0};int result=VK_SUCCESS;
 VkResult vkGetPhysicalDeviceImageFormatProperties2(uintptr_t,const VkPhysicalDeviceImageFormatInfo2 *q,VkImageFormatProperties2 *p){
  calls++;if(result)return result;p->imageFormatProperties={{q->format+1,q->type+2,q->tiling+3},q->usage+4,q->flags+5,7,1234567890123ull};
  if(p->pNext){auto e=static_cast<VkExternalImageFormatProperties *>(p->pNext);auto i=static_cast<VkPhysicalDeviceExternalImageFormatInfo *>(q->pNext);e->externalMemoryProperties.externalMemoryFeatures=i->handleType+8;}return VK_SUCCESS;
 }
 Driver *vki(){return this;}
};
bool pwCsTrace(){return false;}struct PwCsScope {explicit PwCsScope(unsigned){}};
void pwCsFormat(bool){}
struct Times {uint64_t formats[2]={};};Times& pwCsTimes(){static Times t;return t;}
class DxvkAdapter {
 Driver *m_instance;uintptr_t m_handle=1;bool m_pwFormatCacheOn;
 mutable PwCsFormatCache<DxvkFormatLimits,std::mutex> m_pwFormatCache;
public:
 DxvkAdapter(Driver& d,bool on):m_instance(&d),m_pwFormatCacheOn(on){}
 std::optional<DxvkFormatLimits> getFormatLimits(const DxvkFormatQuery&) const;
};
}
'''
MAIN=r'''
int main(){using namespace dxvk;
 Driver d;DxvkAdapter cached(d,true),plain(d,false);DxvkFormatQuery q={1,2,3,4,5,6};
 auto a=cached.getFormatLimits(q),b=cached.getFormatLimits(q);assert(a&&b&&d.calls==1);
 assert(a->maxExtent.width==2&&a->maxExtent.height==4&&a->maxExtent.depth==6&&a->maxMipLevels==8&&a->maxArrayLayers==10&&a->sampleCounts==7&&a->maxResourceSize==1234567890123ull&&a->externalFeatures==14);
 for(unsigned i=0;i<6;i++){auto v=q;switch(i){case 0:v.format++;break;case 1:v.type++;break;case 2:v.tiling++;break;case 3:v.usage++;break;case 4:v.flags++;break;case 5:v.handleType++;break;}assert(cached.getFormatLimits(v));}assert(d.calls==7);
 d.result=VK_ERROR_FORMAT_NOT_SUPPORTED;q.format=200;assert(!cached.getFormatLimits(q)&&!cached.getFormatLimits(q)&&d.calls==8);
 d.result=VK_ERROR_OUT_OF_HOST_MEMORY;q.format=201;assert(!cached.getFormatLimits(q)&&!cached.getFormatLimits(q)&&d.calls==10);
 d.result=VK_SUCCESS;assert(cached.getFormatLimits(q)&&d.calls==11);plain.getFormatLimits(q);plain.getFormatLimits(q);assert(d.calls==13);
 unsigned before=d.calls;std::vector<std::thread> threads;for(unsigned i=0;i<8;i++)threads.emplace_back([&]{for(unsigned j=0;j<10000;j++)assert(cached.getFormatLimits(q));});for(auto& t:threads)t.join();assert(d.calls==before);
 {DxvkAdapter second(d,true);assert(second.getFormatLimits(q));}assert(d.calls==before+1);
 for(unsigned i=0;i<130;i++){auto key=q;key.format=1000+i;assert(cached.getFormatLimits(key));}before=d.calls;assert(cached.getFormatLimits(q)&&d.calls==before+1);
}
'''
def function(text,start):
    a=text.index(start);b=text.index('{',a);depth=1;i=b+1
    while depth:
        if text[i]=='{':depth+=1
        elif text[i]=='}':depth-=1
        i+=1
    return text[a:i]

p=argparse.ArgumentParser();p.add_argument('--source',type=Path,required=True);a=p.parse_args()
with tempfile.TemporaryDirectory() as directory:
    work=Path(directory);source=work/'source'
    for relative in ('src/dxvk/dxvk_adapter.h','src/dxvk/dxvk_adapter.cpp','src/dxvk/dxvk_cs.h','src/dxvk/dxvk_cs.cpp','src/dxvk/dxvk_context.cpp','src/d3d9/d3d9_device.cpp','src/util/util_flush.cpp'):
        path=source/relative;path.parent.mkdir(parents=True,exist_ok=True);shutil.copyfile(a.source/relative,path)
    parallel(source);patch(source)
    method=function((source/'src/dxvk/dxvk_adapter.cpp').read_text(),'  std::optional<DxvkFormatLimits> DxvkAdapter::getFormatLimits(')
    (work/'test.cpp').write_text(TYPES+'\nnamespace dxvk {\n'+method+'\n}\n'+MAIN)
    flags=['c++','-std=c++17','-O1','-g','-Wall','-Wextra','-Werror','-Wno-missing-field-initializers','-fsanitize=address,undefined','-fno-omit-frame-pointer','-pthread','-I'+str(ROOT/'platform/ps4')]
    subprocess.run([*flags,str(work/'test.cpp'),'-o',str(work/'check')],check=True);subprocess.run([str(work/'check')],check=True)
    shutil.copyfile(a.source/'src/util/util_flush.h',work/'util_flush.h')
    actual=(source/'src/util/util_flush.cpp').read_text().replace('#include "util_env.h"','')
    test=r'''
#include <cassert>
#include <string>
#include <algorithm>
static bool enabled;
namespace dxvk {namespace env {std::string getEnvVar(const char*){return enabled?"1":"0";}}}
'''+actual+r'''
int main(int argc,char**){using namespace dxvk;enabled=argc==2;
 GpuFlushTracker t(GpuFlushType::ImplicitWeakHint);t.notifyFlush(0,10);
 assert(!t.considerFlush(GpuFlushType::ImplicitWeakHint,0,8));
 assert(t.considerFlush(GpuFlushType::ImplicitWeakHint,6,8)==!enabled);
 assert(t.considerFlush(GpuFlushType::ImplicitWeakHint,12,8));
 t.notifyFlush(0,10);assert(t.considerFlush(GpuFlushType::ImplicitStrongHint,3,8));
 t.notifyFlush(0,10);assert(t.considerFlush(GpuFlushType::ImplicitSynchronization,1,10));
 t.notifyFlush(0,10);assert(t.considerFlush(GpuFlushType::ExplicitFlush,1,8));
 t.notifyFlush(0,10);assert(!t.considerFlush(GpuFlushType::ImplicitStrongHint,1,8));assert(t.considerFlush(GpuFlushType::ImplicitWeakHint,3,8));
}
'''
    (work/'flush.cpp').write_text(test);subprocess.run([*flags,'-I'+str(work),str(work/'flush.cpp'),'-o',str(work/'flush')],check=True)
    for args in ([],['on']):subprocess.run([str(work/'flush'),*args],check=True)
print('PASS: actual DXVK query/cache fields, negative/transient results, concurrency, eviction, adapter isolation; actual weak-flush off/on and stronger/explicit/synchronization decisions')
