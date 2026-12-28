/* SPDX-License-Identifier: MIT
 * Fixed-work Vulkan microbenchmarks. CPU samples cover acquire, recording,
 * submission, present enqueue and fence completion, not scanout/display time.
 * No shader compilation or disk I/O occurs inside measured iterations. */
#define VK_USE_PLATFORM_WIN32_KHR
#include <windows.h>
#include <vulkan/vulkan.h>
#include <stdio.h>
#include <stdint.h>
#include <string.h>
#include <stdlib.h>
#include <math.h>
#include <io.h>
#include <fcntl.h>
#include "perfbench_stats.h"

enum { PB_BYTES=1024*1024, PB_SMALL=64*1024, PB_UPLOADS=16, PB_COMMANDS=8, PB_IMAGES=8, PB_MAX_SAMPLES=200000 };
static const char *const pb_cases[]={"submit","copy","update","upload","wait"};
static const uint32_t pb_pattern=0x3f17a95c;
struct pb_buffer {VkBuffer buffer;VkDeviceMemory memory;void *mapped;VkDeviceSize allocated;uint32_t type;};
static VkInstance instance;
static VkPhysicalDevice gpu;
static VkDevice device;
static VkSurfaceKHR surface;
static VkSwapchainKHR swapchain;
static VkQueue queue;
static VkCommandPool pool;
static VkCommandBuffer commands[PB_COMMANDS];
static VkFence fence;
static VkSemaphore acquired, rendered[PB_IMAGES];
static VkImage images[PB_IMAGES];
static uint32_t image_count, family;
static VkExtent2D extent;
static VkQueryPool queries;
static VkPhysicalDeviceProperties properties;
static VkPhysicalDeviceMemoryProperties memory_properties;
static VkQueueFamilyProperties queue_properties;
static VkPresentModeKHR present_mode;
static PFN_vkCmdCopyBuffer2KHR copy2;
static struct pb_buffer source,destination,readback,uploads[PB_UPLOADS];
static uint32_t *upload_payload;
static LARGE_INTEGER frequency;
static HWND window;
static int cancelled,failed;
static char session[25],case_name[16],output_base[MAX_PATH],run_label[49];
static char output_directory[180]="C:\\orbis\\perf-benchmark";
static unsigned step,expected_flags=UINT32_MAX,warmup_ms=2000,measure_ms=8000;
static FILE *log_file;
static FILE *new_file(const char *path)
{
    HANDLE h=CreateFileA(path,GENERIC_WRITE,FILE_SHARE_READ,NULL,CREATE_NEW,FILE_ATTRIBUTE_NORMAL,NULL);
    if(h==INVALID_HANDLE_VALUE)return NULL;
    int fd=_open_osfhandle((intptr_t)h,_O_WRONLY|_O_TEXT);
    if(fd<0){CloseHandle(h);return NULL;}
    FILE *f=_fdopen(fd,"w");if(!f)_close(fd);return f;
}
static int checked(VkResult result,const char *operation)
{
    if(result==VK_SUCCESS)return 1;
    if(log_file){fprintf(log_file,"error operation=%s result=%d\n",operation,result);fflush(log_file);}
    failed=1;return 0;
}
#define PB_CHECK(x) do {if(!checked((x),#x))return 0;} while(0)
static double clock_ms(void)
{ LARGE_INTEGER now;QueryPerformanceCounter(&now);return (double)now.QuadPart*1000.0/frequency.QuadPart; }
static LRESULT CALLBACK proc(HWND hwnd,UINT msg,WPARAM w,LPARAM l)
{
    if(msg==WM_CLOSE){cancelled=1;return 0;}
    if(msg==WM_KEYDOWN&&w==VK_ESCAPE){cancelled=1;return 0;}
    if(msg==WM_PAINT){PAINTSTRUCT p;HDC dc=BeginPaint(hwnd,&p);RECT r;GetClientRect(hwnd,&r);
        SetBkColor(dc,RGB(12,20,32));SetTextColor(dc,RGB(220,235,245));
        DrawTextA(dc,"OrbisDesk performance benchmark\nFixed work, GPU readback and raw frame samples\n\nProgress is shown in the window title.\nClose the window or press Escape to cancel.",-1,&r,DT_CENTER|DT_WORDBREAK);EndPaint(hwnd,&p);return 0;}
    return DefWindowProcW(hwnd,msg,w,l);
}
static int messages(void)
{MSG msg;while(PeekMessageW(&msg,NULL,0,0,PM_REMOVE)){if(msg.message==WM_QUIT)cancelled=1;TranslateMessage(&msg);DispatchMessageW(&msg);}return !cancelled;}
static int has_extension(const char *name)
{
    uint32_t count=0;if(vkEnumerateDeviceExtensionProperties(gpu,NULL,&count,NULL)!=VK_SUCCESS||count>1024)return 0;
    VkExtensionProperties *list=calloc(count,sizeof(*list));if(!list)return 0;
    int found=0;if(vkEnumerateDeviceExtensionProperties(gpu,NULL,&count,list)==VK_SUCCESS)
        for(uint32_t i=0;i<count;i++)if(!strcmp(list[i].extensionName,name))found=1;
    free(list);return found;
}
static int make_buffer(struct pb_buffer *b,VkDeviceSize size,int host,int prefer_uncached)
{
    VkBufferCreateInfo info={.sType=VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO,.size=size,
        .usage=VK_BUFFER_USAGE_TRANSFER_SRC_BIT|VK_BUFFER_USAGE_TRANSFER_DST_BIT,.sharingMode=VK_SHARING_MODE_EXCLUSIVE};
    PB_CHECK(vkCreateBuffer(device,&info,NULL,&b->buffer));
    VkMemoryRequirements requirements;vkGetBufferMemoryRequirements(device,b->buffer,&requirements);
    uint32_t chosen=UINT32_MAX;int best=-100;
    for(uint32_t i=0;i<memory_properties.memoryTypeCount;i++) {
        VkMemoryPropertyFlags f=memory_properties.memoryTypes[i].propertyFlags;
        if(!(requirements.memoryTypeBits&(1u<<i)))continue;
        if(host&&(f&(VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT|VK_MEMORY_PROPERTY_HOST_COHERENT_BIT))!=(VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT|VK_MEMORY_PROPERTY_HOST_COHERENT_BIT))continue;
        int score=host?(prefer_uncached?(!(f&VK_MEMORY_PROPERTY_HOST_CACHED_BIT)?10:0):((f&VK_MEMORY_PROPERTY_HOST_CACHED_BIT)?10:0)):((f&VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT)?10:0);
        if(score>best){best=score;chosen=i;}
    }
    if(chosen==UINT32_MAX){failed=1;return 0;}
    VkMemoryAllocateInfo alloc={.sType=VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO,.allocationSize=requirements.size,.memoryTypeIndex=chosen};
    PB_CHECK(vkAllocateMemory(device,&alloc,NULL,&b->memory));PB_CHECK(vkBindBufferMemory(device,b->buffer,b->memory,0));
    b->allocated=requirements.size;b->type=chosen;
    if(host)PB_CHECK(vkMapMemory(device,b->memory,0,size,0,&b->mapped));
    fprintf(log_file,"buffer bytes=%llu allocated=%llu type=%u properties=0x%x host=%d prefer_uncached=%d\n",
        (unsigned long long)size,(unsigned long long)b->allocated,chosen,memory_properties.memoryTypes[chosen].propertyFlags,host,prefer_uncached);
    return 1;
}
static void drop_buffer(struct pb_buffer *b)
{if(b->mapped)vkUnmapMemory(device,b->memory);if(b->buffer)vkDestroyBuffer(device,b->buffer,NULL);if(b->memory)vkFreeMemory(device,b->memory,NULL);memset(b,0,sizeof(*b));}
static int initialize(void)
{
    uint32_t instance_version=VK_API_VERSION_1_0;
    PFN_vkEnumerateInstanceVersion version=(PFN_vkEnumerateInstanceVersion)vkGetInstanceProcAddr(NULL,"vkEnumerateInstanceVersion");
    if(version)PB_CHECK(version(&instance_version));
    uint32_t api=instance_version>=VK_API_VERSION_1_3?VK_API_VERSION_1_3:VK_API_VERSION_1_1;
    const char *ie[]={VK_KHR_SURFACE_EXTENSION_NAME,VK_KHR_WIN32_SURFACE_EXTENSION_NAME};
    VkApplicationInfo app={.sType=VK_STRUCTURE_TYPE_APPLICATION_INFO,.pApplicationName="OrbisDesk perfbench",.apiVersion=api};
    VkInstanceCreateInfo ii={.sType=VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO,.pApplicationInfo=&app,.enabledExtensionCount=2,.ppEnabledExtensionNames=ie};
    PB_CHECK(vkCreateInstance(&ii,NULL,&instance));
    VkWin32SurfaceCreateInfoKHR si={.sType=VK_STRUCTURE_TYPE_WIN32_SURFACE_CREATE_INFO_KHR,.hinstance=GetModuleHandleW(NULL),.hwnd=window};
    PB_CHECK(vkCreateWin32SurfaceKHR(instance,&si,NULL,&surface));
    uint32_t count=0;PB_CHECK(vkEnumeratePhysicalDevices(instance,&count,NULL));if(!count||count>16)return 0;
    VkPhysicalDevice devices[16];PB_CHECK(vkEnumeratePhysicalDevices(instance,&count,devices));gpu=devices[0];
    vkGetPhysicalDeviceProperties(gpu,&properties);vkGetPhysicalDeviceMemoryProperties(gpu,&memory_properties);
    uint32_t families=0;vkGetPhysicalDeviceQueueFamilyProperties(gpu,&families,NULL);if(families>64)return 0;
    VkQueueFamilyProperties qs[64];vkGetPhysicalDeviceQueueFamilyProperties(gpu,&families,qs);family=UINT32_MAX;
    for(uint32_t i=0;i<families;i++){VkBool32 supported=0;PB_CHECK(vkGetPhysicalDeviceSurfaceSupportKHR(gpu,i,surface,&supported));if(supported&&(qs[i].queueFlags&VK_QUEUE_GRAPHICS_BIT)){family=i;queue_properties=qs[i];break;}}
    if(family==UINT32_MAX)return 0;
    const char *de[2]={VK_KHR_SWAPCHAIN_EXTENSION_NAME,VK_KHR_COPY_COMMANDS_2_EXTENSION_NAME};
    int ext_copy=has_extension(VK_KHR_COPY_COMMANDS_2_EXTENSION_NAME);
    if(!ext_copy&&(api<VK_API_VERSION_1_3||properties.apiVersion<VK_API_VERSION_1_3)){fprintf(log_file,"unsupported=copy_commands2\n");return 0;}
    float priority=1;VkDeviceQueueCreateInfo qi={.sType=VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO,.queueFamilyIndex=family,.queueCount=1,.pQueuePriorities=&priority};
    VkDeviceCreateInfo di={.sType=VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO,.queueCreateInfoCount=1,.pQueueCreateInfos=&qi,.enabledExtensionCount=ext_copy?2:1,.ppEnabledExtensionNames=de};
    PB_CHECK(vkCreateDevice(gpu,&di,NULL,&device));vkGetDeviceQueue(device,family,0,&queue);
    copy2=(PFN_vkCmdCopyBuffer2KHR)vkGetDeviceProcAddr(device,ext_copy?"vkCmdCopyBuffer2KHR":"vkCmdCopyBuffer2");if(!copy2)return 0;
    VkSurfaceCapabilitiesKHR caps;PB_CHECK(vkGetPhysicalDeviceSurfaceCapabilitiesKHR(gpu,surface,&caps));
    if(!(caps.supportedUsageFlags&VK_IMAGE_USAGE_TRANSFER_DST_BIT)){fprintf(log_file,"unsupported=swapchain_transfer_dst\n");return 0;}
    VkSurfaceFormatKHR formats[32];count=32;PB_CHECK(vkGetPhysicalDeviceSurfaceFormatsKHR(gpu,surface,&count,formats));if(!count)return 0;
    VkSurfaceFormatKHR format=formats[0];if(format.format==VK_FORMAT_UNDEFINED)format.format=VK_FORMAT_B8G8R8A8_UNORM;
    VkPresentModeKHR modes[32];count=32;PB_CHECK(vkGetPhysicalDeviceSurfacePresentModesKHR(gpu,surface,&count,modes));present_mode=VK_PRESENT_MODE_FIFO_KHR;
    for(uint32_t i=0;i<count;i++)if(modes[i]==VK_PRESENT_MODE_IMMEDIATE_KHR)present_mode=VK_PRESENT_MODE_IMMEDIATE_KHR;
    extent=caps.currentExtent;if(extent.width==UINT32_MAX){extent.width=640;extent.height=360;}
    uint32_t wanted=caps.minImageCount+1;if(caps.maxImageCount&&wanted>caps.maxImageCount)wanted=caps.maxImageCount;
    VkSurfaceTransformFlagBitsKHR transform=(caps.supportedTransforms&VK_SURFACE_TRANSFORM_IDENTITY_BIT_KHR)?VK_SURFACE_TRANSFORM_IDENTITY_BIT_KHR:caps.currentTransform;
    VkCompositeAlphaFlagBitsKHR alpha=VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR;
    if(!(caps.supportedCompositeAlpha&alpha)){alpha=(VkCompositeAlphaFlagBitsKHR)(caps.supportedCompositeAlpha&(~caps.supportedCompositeAlpha+1));}
    VkSwapchainCreateInfoKHR sc={.sType=VK_STRUCTURE_TYPE_SWAPCHAIN_CREATE_INFO_KHR,.surface=surface,.minImageCount=wanted,.imageFormat=format.format,.imageColorSpace=format.colorSpace,
        .imageExtent=extent,.imageArrayLayers=1,.imageUsage=VK_IMAGE_USAGE_TRANSFER_DST_BIT,.imageSharingMode=VK_SHARING_MODE_EXCLUSIVE,.preTransform=transform,.compositeAlpha=alpha,.presentMode=present_mode,.clipped=VK_TRUE};
    PB_CHECK(vkCreateSwapchainKHR(device,&sc,NULL,&swapchain));image_count=PB_IMAGES;PB_CHECK(vkGetSwapchainImagesKHR(device,swapchain,&image_count,images));
    VkCommandPoolCreateInfo pi={.sType=VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO,.flags=VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT,.queueFamilyIndex=family};
    PB_CHECK(vkCreateCommandPool(device,&pi,NULL,&pool));
    VkCommandBufferAllocateInfo ca={.sType=VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO,.commandPool=pool,.level=VK_COMMAND_BUFFER_LEVEL_PRIMARY,.commandBufferCount=PB_COMMANDS};
    PB_CHECK(vkAllocateCommandBuffers(device,&ca,commands));
    VkFenceCreateInfo fi={.sType=VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};PB_CHECK(vkCreateFence(device,&fi,NULL,&fence));
    VkSemaphoreCreateInfo sem={.sType=VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO};PB_CHECK(vkCreateSemaphore(device,&sem,NULL,&acquired));
    for(uint32_t i=0;i<image_count;i++)PB_CHECK(vkCreateSemaphore(device,&sem,NULL,&rendered[i]));
    if(queue_properties.timestampValidBits){VkQueryPoolCreateInfo q={.sType=VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO,.queryType=VK_QUERY_TYPE_TIMESTAMP,.queryCount=2};PB_CHECK(vkCreateQueryPool(device,&q,NULL,&queries));}
    upload_payload=malloc(PB_BYTES);
    if(!upload_payload){fprintf(log_file,"error=cpu_payload_allocation\n");return 0;}
    for(unsigned i=0;i<PB_BYTES/4;i++)upload_payload[i]=pb_pattern^(i*0x9e3779b9u);
    if(!make_buffer(&source,PB_BYTES,1,1)||!make_buffer(&destination,PB_BYTES,0,0)||!make_buffer(&readback,PB_BYTES,1,0))return 0;
    for(unsigned i=0;i<PB_UPLOADS;i++)if(!make_buffer(&uploads[i],PB_SMALL,1,1))return 0;
    for(unsigned i=0;i<PB_BYTES/4;i++)((uint32_t *)source.mapped)[i]=pb_pattern;
    fprintf(log_file,"device=%s api=%u present_mode=%u extent=%ux%u timestamp_bits=%u timestamp_period_ns=%.6f\n",properties.deviceName,properties.apiVersion,present_mode,extent.width,extent.height,queue_properties.timestampValidBits,properties.limits.timestampPeriod);
    fflush(log_file);return 1;
}
static void transfer_barrier(VkCommandBuffer cmd)
{
    VkMemoryBarrier b={.sType=VK_STRUCTURE_TYPE_MEMORY_BARRIER,.srcAccessMask=VK_ACCESS_TRANSFER_WRITE_BIT,.dstAccessMask=VK_ACCESS_TRANSFER_READ_BIT|VK_ACCESS_TRANSFER_WRITE_BIT};
    vkCmdPipelineBarrier(cmd,VK_PIPELINE_STAGE_TRANSFER_BIT,VK_PIPELINE_STAGE_TRANSFER_BIT,0,1,&b,0,NULL,0,NULL);
}
static int wait_fence(void)
{
    double start=clock_ms();VkResult r;
    do {r=vkWaitForFences(device,1,&fence,VK_TRUE,10000000);if(r==VK_SUCCESS)return 1;if(r!=VK_TIMEOUT)return checked(r,"vkWaitForFences");if(!messages())return 0;}while(clock_ms()-start<5000);
    fprintf(log_file,"error=fence_timeout_5s\n");failed=1;return 0;
}
static int iteration(unsigned which,struct pb_sample *sample)
{
    double begin=clock_ms(),upload_start=begin;uint32_t image;
    /* Normal CPU heap payload, prepared outside the timed loop. */
    if(which==3)for(unsigned i=0;i<PB_UPLOADS;i++)memcpy(uploads[i].mapped,(const unsigned char *)upload_payload+i*PB_SMALL,PB_SMALL);
    sample->upload_ms=clock_ms()-upload_start;
    PB_CHECK(vkAcquireNextImageKHR(device,swapchain,5000000000ull,acquired,VK_NULL_HANDLE,&image));
    PB_CHECK(vkResetFences(device,1,&fence));PB_CHECK(vkResetCommandPool(device,pool,0));
    unsigned batches=which==0?PB_COMMANDS:1;
    uint32_t update[128];for(unsigned i=0;i<128;i++)update[i]=pb_pattern; /* 512 < RADV's 1024-byte inline threshold. */
    for(unsigned b=0;b<batches;b++) {
        VkCommandBuffer cmd=commands[b];VkCommandBufferBeginInfo bi={.sType=VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO,.flags=VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT};PB_CHECK(vkBeginCommandBuffer(cmd,&bi));
        if(!b&&queries){vkCmdResetQueryPool(cmd,queries,0,2);vkCmdWriteTimestamp(cmd,VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT,queries,0);}
        if(which==0)vkCmdFillBuffer(cmd,destination.buffer,(VkDeviceSize)b*(PB_BYTES/PB_COMMANDS),PB_BYTES/PB_COMMANDS,pb_pattern);
        else if(which==1){VkBufferCopy2KHR regions[256];for(unsigned i=0;i<256;i++)regions[i]=(VkBufferCopy2KHR){.sType=VK_STRUCTURE_TYPE_BUFFER_COPY_2_KHR,.srcOffset=i*4096,.dstOffset=i*4096,.size=4096};
            VkCopyBufferInfo2KHR info={.sType=VK_STRUCTURE_TYPE_COPY_BUFFER_INFO_2_KHR,.srcBuffer=source.buffer,.dstBuffer=destination.buffer,.regionCount=256,.pRegions=regions};copy2(cmd,&info);}
        else if(which==2)for(unsigned i=0;i<PB_BYTES/sizeof(update);i++)vkCmdUpdateBuffer(cmd,destination.buffer,(VkDeviceSize)i*sizeof(update),sizeof(update),update);
        else if(which==3)for(unsigned i=0;i<PB_UPLOADS;i++){VkBufferCopy region={0,i*PB_SMALL,PB_SMALL};vkCmdCopyBuffer(cmd,uploads[i].buffer,destination.buffer,1,&region);}
        else { /* predictable GPU work followed by a real CPU fence wait */
            for(unsigned i=0;i<32;i++){vkCmdFillBuffer(cmd,destination.buffer,0,PB_BYTES,pb_pattern);transfer_barrier(cmd);}
        }
        if(b==batches-1){
            VkImageMemoryBarrier barrier={.sType=VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER,.srcAccessMask=0,.dstAccessMask=VK_ACCESS_TRANSFER_WRITE_BIT,.oldLayout=VK_IMAGE_LAYOUT_UNDEFINED,.newLayout=VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                .srcQueueFamilyIndex=VK_QUEUE_FAMILY_IGNORED,.dstQueueFamilyIndex=VK_QUEUE_FAMILY_IGNORED,.image=images[image],.subresourceRange={VK_IMAGE_ASPECT_COLOR_BIT,0,1,0,1}};
            vkCmdPipelineBarrier(cmd,VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT,VK_PIPELINE_STAGE_TRANSFER_BIT,0,0,NULL,0,NULL,1,&barrier);
            VkClearColorValue color={{0.04f+which*0.08f,0.12f,0.22f,1}};vkCmdClearColorImage(cmd,images[image],VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,&color,1,&barrier.subresourceRange);
            barrier.srcAccessMask=VK_ACCESS_TRANSFER_WRITE_BIT;barrier.dstAccessMask=0;barrier.oldLayout=VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;barrier.newLayout=VK_IMAGE_LAYOUT_PRESENT_SRC_KHR;
            vkCmdPipelineBarrier(cmd,VK_PIPELINE_STAGE_TRANSFER_BIT,VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT,0,0,NULL,0,NULL,1,&barrier);
            if(queries)vkCmdWriteTimestamp(cmd,VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT,queries,1);
        }
        PB_CHECK(vkEndCommandBuffer(cmd));
        VkPipelineStageFlags stage=VK_PIPELINE_STAGE_TRANSFER_BIT;
        VkSubmitInfo submit={.sType=VK_STRUCTURE_TYPE_SUBMIT_INFO,.waitSemaphoreCount=b?0:1,.pWaitSemaphores=&acquired,.pWaitDstStageMask=&stage,.commandBufferCount=1,.pCommandBuffers=&cmd,
            .signalSemaphoreCount=b==batches-1?1:0,.pSignalSemaphores=&rendered[image]};
        PB_CHECK(vkQueueSubmit(queue,1,&submit,b==batches-1?fence:VK_NULL_HANDLE));
    }
    VkPresentInfoKHR present={.sType=VK_STRUCTURE_TYPE_PRESENT_INFO_KHR,.waitSemaphoreCount=1,.pWaitSemaphores=&rendered[image],.swapchainCount=1,.pSwapchains=&swapchain,.pImageIndices=&image};
    PB_CHECK(vkQueuePresentKHR(queue,&present));if(!wait_fence())return 0;
    sample->cpu_ms=clock_ms()-begin;sample->gpu_ms=-1;
    if(queries){uint64_t ticks[2];PB_CHECK(vkGetQueryPoolResults(device,queries,0,2,sizeof(ticks),ticks,sizeof(uint64_t),VK_QUERY_RESULT_64_BIT));
        uint64_t mask=queue_properties.timestampValidBits==64?UINT64_MAX:((1ull<<queue_properties.timestampValidBits)-1);
        sample->gpu_ms=((ticks[1]-ticks[0])&mask)*properties.limits.timestampPeriod/1e6;}
    return 1;
}
static int verify(unsigned which)
{
    PB_CHECK(vkResetCommandPool(device,pool,0));PB_CHECK(vkResetFences(device,1,&fence));
    VkCommandBufferBeginInfo bi={.sType=VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO,.flags=VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT};PB_CHECK(vkBeginCommandBuffer(commands[0],&bi));
    transfer_barrier(commands[0]);VkBufferCopy region={0,0,PB_BYTES};vkCmdCopyBuffer(commands[0],destination.buffer,readback.buffer,1,&region);
    VkMemoryBarrier host={.sType=VK_STRUCTURE_TYPE_MEMORY_BARRIER,.srcAccessMask=VK_ACCESS_TRANSFER_WRITE_BIT,.dstAccessMask=VK_ACCESS_HOST_READ_BIT};
    vkCmdPipelineBarrier(commands[0],VK_PIPELINE_STAGE_TRANSFER_BIT,VK_PIPELINE_STAGE_HOST_BIT,0,1,&host,0,NULL,0,NULL);
    PB_CHECK(vkEndCommandBuffer(commands[0]));VkSubmitInfo submit={.sType=VK_STRUCTURE_TYPE_SUBMIT_INFO,.commandBufferCount=1,.pCommandBuffers=&commands[0]};PB_CHECK(vkQueueSubmit(queue,1,&submit,fence));if(!wait_fence())return 0;
    for(unsigned i=0;i<PB_BYTES/4;i++){
        uint32_t expected=which==3?upload_payload[i]:pb_pattern;
        if(((uint32_t *)readback.mapped)[i]!=expected){fprintf(log_file,"error=readback word=%u actual=%08x expected=%08x\n",i,((uint32_t *)readback.mapped)[i],expected);failed=1;return 0;}
    }
    return 1;
}
static int run_case(unsigned which)
{
    struct pb_sample *samples=calloc(PB_MAX_SAMPLES,sizeof(*samples));double *values=malloc(PB_MAX_SAMPLES*sizeof(*values));if(!samples||!values){free(samples);free(values);return 0;}
    size_t count=0;double phase_start=clock_ms(),title_at=0,measured_elapsed=0;
    struct pb_sample scratch;
    for(unsigned phase=0;phase<2;phase++){
        double duration=phase?measure_ms:warmup_ms;phase_start=clock_ms();
        do {
            if(!messages()||!iteration(which,phase?&samples[count]:&scratch))goto fail;
            if(phase&&++count==PB_MAX_SAMPLES){fprintf(log_file,"error=sample_capacity_reached\n");goto fail;}
            double now=clock_ms();if(now-title_at>500){char title[200];snprintf(title,sizeof(title),"OrbisDesk benchmark - %s - %s %.1f / %.1f s",pb_cases[which],phase?"measuring":"warming up",(now-phase_start)/1000,duration/1000);SetWindowTextA(window,title);title_at=now;}
        }while(clock_ms()-phase_start<duration);
        if(phase)measured_elapsed=clock_ms()-phase_start;
        if(!verify(which))goto fail;
    }
    char path[MAX_PATH];snprintf(path,sizeof(path),"%s-%s.csv",output_base,pb_cases[which]);FILE *csv=new_file(path);if(!csv)goto fail;
    fprintf(csv,"frame,cpu_iteration_ms,gpu_span_ms,cpu_upload_ms\n");
    for(size_t i=0;i<count;i++)fprintf(csv,"%llu,%.9f,%.9f,%.9f\n",(unsigned long long)i,samples[i].cpu_ms,samples[i].gpu_ms,samples[i].upload_ms);
    if(fclose(csv))goto fail;
    for(size_t i=0;i<count;i++)values[i]=samples[i].cpu_ms;struct pb_stats cpu=pb_statistics(values,count);
    struct pb_stats gpu_stats={0};if(queries){for(size_t i=0;i<count;i++)values[i]=samples[i].gpu_ms;gpu_stats=pb_statistics(values,count);}
    fprintf(log_file,"case=%s status=pass samples=%llu verified_bytes=%u per_frame_transfer_bytes=%u measurement_elapsed_ms=%.6f present_fps=%.6f cpu_mean_ms=%.6f p50_ms=%.6f p95_ms=%.6f p99_ms=%.6f max_ms=%.6f over34=%llu over50=%llu over100=%llu over250=%llu gpu_available=%d gpu_mean_ms=%.6f gpu_p95_ms=%.6f gpu_p99_ms=%.6f\n",
        pb_cases[which],(unsigned long long)count,PB_BYTES,which==4?32*PB_BYTES:PB_BYTES,measured_elapsed,count*1000.0/measured_elapsed,cpu.mean,cpu.p50,cpu.p95,cpu.p99,cpu.max,
        (unsigned long long)cpu.over_34,(unsigned long long)cpu.over_50,(unsigned long long)cpu.over_100,(unsigned long long)cpu.over_250,!!queries,gpu_stats.mean,gpu_stats.p95,gpu_stats.p99);
    fflush(log_file);free(samples);free(values);return 1;
fail:free(samples);free(values);return 0;
}
static void cleanup(void)
{
    if(device){vkDeviceWaitIdle(device);drop_buffer(&source);drop_buffer(&destination);drop_buffer(&readback);for(unsigned i=0;i<PB_UPLOADS;i++)drop_buffer(&uploads[i]);
        if(queries)vkDestroyQueryPool(device,queries,NULL);if(fence)vkDestroyFence(device,fence,NULL);if(acquired)vkDestroySemaphore(device,acquired,NULL);
        for(unsigned i=0;i<image_count;i++)if(rendered[i])vkDestroySemaphore(device,rendered[i],NULL);
        if(pool)vkDestroyCommandPool(device,pool,NULL);if(swapchain)vkDestroySwapchainKHR(device,swapchain,NULL);vkDestroyDevice(device,NULL);}
    if(surface)vkDestroySurfaceKHR(instance,surface,NULL);if(instance)vkDestroyInstance(instance,NULL);
    free(upload_payload);upload_payload=NULL;
}
static int number(const char *text,unsigned *value,unsigned max)
{char *end;unsigned long n;if(!text[0]||text[0]=='-')return 0;n=strtoul(text,&end,10);if(*end||n>max)return 0;*value=(unsigned)n;return 1;}
int main(int argc,char **argv)
{
    QueryPerformanceFrequency(&frequency);strcpy(case_name,"all");
    SYSTEMTIME now;GetSystemTime(&now);snprintf(session,sizeof(session),"single-%04u%02u%02u%02u%02u%02u",now.wYear,now.wMonth,now.wDay,now.wHour,now.wMinute,now.wSecond);
    for(int i=1;i<argc;i+=2){if(i+1==argc)return 2;const char *v=argv[i+1];
        if(!strcmp(argv[i],"--case")){if(strlen(v)>=sizeof(case_name))return 2;strcpy(case_name,v);}
        else if(!strcmp(argv[i],"--session")){if(!*v||strlen(v)>=sizeof(session))return 2;for(const char *p=v;*p;p++)if(!((*p>='a'&&*p<='z')||(*p>='0'&&*p<='9')||*p=='-'))return 2;strcpy(session,v);}
        else if(!strcmp(argv[i],"--step")){if(!number(v,&step,74))return 2;}
        else if(!strcmp(argv[i],"--expected-flags")){if(!number(v,&expected_flags,31))return 2;}
        else if(!strcmp(argv[i],"--warmup-ms")){if(!number(v,&warmup_ms,30000)||warmup_ms<100)return 2;}
        else if(!strcmp(argv[i],"--measure-ms")){if(!number(v,&measure_ms,60000)||measure_ms<100)return 2;}
        else if(!strcmp(argv[i],"--output-dir")){if(!*v||strlen(v)>=sizeof(output_directory))return 2;strcpy(output_directory,v);}
        else return 2;
    }
    int which=-1;for(unsigned i=0;i<5;i++)if(!strcmp(case_name,pb_cases[i]))which=(int)i;if(which<0&&strcmp(case_name,"all"))return 2;
    CreateDirectoryA(output_directory,NULL);
    snprintf(output_base,sizeof(output_base),"%s\\%s-s%02u",output_directory,session,step);
    char path[MAX_PATH];snprintf(path,sizeof(path),"%s.log",output_base);log_file=new_file(path);if(!log_file)return 3;
    DWORD env=GetEnvironmentVariableA("ORBIS_PERF_RUN",run_label,sizeof(run_label));if(!env||env>=sizeof(run_label))strcpy(run_label,"unrecorded");
    fprintf(log_file,"PWPERFBENCH schema=2 session=%s step=%u case=%s expected_flags=%u run=%s warmup_ms=%u measure_ms=%u work_bytes=%u upload_source=cpu_heap upload_pattern=indexed-v1\n",session,step,case_name,expected_flags,run_label,warmup_ms,measure_ms,PB_BYTES);fflush(log_file);
    HINSTANCE module=GetModuleHandleW(NULL);WNDCLASSW wc={.lpfnWndProc=proc,.hInstance=module,.lpszClassName=L"OrbisPerfBench",.hCursor=LoadCursorW(NULL,(LPCWSTR)IDC_ARROW)};RegisterClassW(&wc);
    window=CreateWindowW(wc.lpszClassName,L"OrbisDesk performance benchmark",WS_OVERLAPPED|WS_CAPTION|WS_SYSMENU|WS_VISIBLE,80,80,656,400,NULL,NULL,module,NULL);
    int ok=window&&initialize();if(ok){if(which>=0)ok=run_case((unsigned)which);else for(unsigned i=0;i<5&&ok;i++)ok=run_case(i);}
    cleanup();if(window)DestroyWindow(window);
    fprintf(log_file,"status=%s cancelled=%d failed=%d\n",ok&&!failed&&!cancelled?"pass":"fail",cancelled,failed);
    if(fclose(log_file))ok=0;
    if(ok&&!failed&&!cancelled){snprintf(path,sizeof(path),"%s.done",output_base);FILE *done=new_file(path);if(!done)return 4;
        fprintf(done,"session=%s\nstep=%u\nflags=%u\ncase=%s\nstatus=pass\n",session,step,expected_flags,case_name);
        if(fclose(done))return 4;return 0;}
    return 1;
}
