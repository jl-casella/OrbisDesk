/* SPDX-License-Identifier: MIT */
/* Included around actual transformed Mesa/Crema functions by the Python runner.
 * Kernel allocation, GPU query, locks in unused BO lists and sync objects are host models. */
#include <assert.h>
#include <stdint.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <errno.h>
#include <pthread.h>

typedef pthread_mutex_t simple_mtx_t;
#define SIMPLE_MTX_INITIALIZER PTHREAD_MUTEX_INITIALIZER
#define simple_mtx_lock pthread_mutex_lock
#define simple_mtx_unlock pthread_mutex_unlock
#define simple_mtx_init(m, kind) pthread_mutex_init(m, NULL)
#define simple_mtx_destroy pthread_mutex_destroy
#define mtx_plain 0
#define u_rwlock_destroy(m) ((void)(m))
#define u_rwlock_init(m) ((void)(m))
#define list_inithead(m) ((void)(m))
#define FREE free
#define ARRAY_SIZE(a) (sizeof(a) / sizeof((a)[0]))
#define MIN2(a,b) ((a) < (b) ? (a) : (b))
#define MAX_RINGS_PER_TYPE 8
#define PS4_TRACE(...) ((void)0)

typedef struct { int identity; } ac_drm_device;
static ac_drm_device device;
static int creates, ends, logs, fail_create, trace, neo = 1, fail_info;
static int info_queries, sync_objects;
static bool ps4_traced(void) { return trace; }
#define ps4_log(...) (++logs)
static int ps4_device_create(int fd, bool virt, uint32_t *major, uint32_t *minor, ac_drm_device **out)
{
    ++creates;
    if (fail_create) { fail_create = 0; return -ENOMEM; }
    *out = &device;
    return 0;
}
static void ps4_device_end(ac_drm_device *dev) { assert(dev == &device); ++ends; }
static uintptr_t ac_drm_device_get_cookie(ac_drm_device *dev) { return (uintptr_t)dev; }
static int ac_drm_device_get_fd(ac_drm_device *dev) { return -1; }

/* INSERT SHARED WRAPPERS */

typedef int VkResult;
#define VK_SUCCESS 0
#define VK_ERROR_INITIALIZATION_FAILED -1
#define VK_ERROR_OUT_OF_HOST_MEMORY -2
#define VK_ERROR_INCOMPATIBLE_DRIVER -3
#define RADV_PERFTEST_NO_GTT_SPILL 1
#define RADV_PERFTEST_LOCAL_BOS 2
#define RADV_PERFTEST_NO_SAM 4
#define RADV_PERFTEST_SAM 8
#define RADV_DEBUG_ALL_BOS 1
#define RADV_DEBUG_HANG 2
#define RADV_DEBUG_NO_IB_CHAINING 4
#define RADV_DEBUG_VM 8
#define RADV_DEBUG_ZERO_VRAM 16
#define RADV_DEBUG_DUMP_IBS 32
#define RADV_DEBUG_DUMP_BO_HISTORY 64
#define VK_SYNC_FEATURE_TIMELINE 1
enum amd_ip_type { AMD_IP_SDMA, AMD_IP_COMPUTE, AMD_IP_UVD, AMD_IP_VCN_ENC };
enum ac_query_gpu_info_result { AC_QUERY_GPU_INFO_SUCCESS, AC_QUERY_GPU_INFO_FAIL };
struct radeon_info {
    unsigned drm_major, drm_minor, engines;
    bool is_virtio, has_timeline_syncobj;
    unsigned max_submitted_ibs[4];
    struct { unsigned num_queues; } ip[4];
};
struct vk_sync_type { unsigned features; void *get_value; };
struct timeline_sync_type { struct vk_sync_type sync; };
struct radeon_winsys {
    void (*query_info)(struct radeon_winsys *, struct radeon_info *);
    void (*destroy)(struct radeon_winsys *);
    void *query_value, *read_registers, *query_gpuvm_fault, *get_fd, *get_sync_types,
         *get_sync_provider, *copy_sync_payloads, *reserve_vmid, *unreserve_vmid;
};
struct radv_amdgpu_winsys {
    struct radeon_winsys base;
    ac_drm_device *dev;
    unsigned refcount;
    int fd;
    struct radeon_info info;
    bool chain_ib, debug_all_bos, debug_log_bos, dump_ibs, zero_all_vram_allocs, debug_vm;
    uint64_t perftest;
    FILE *bo_history_logfile;
    struct vk_sync_type syncobj_sync_type;
    struct timeline_sync_type emulated_timeline_sync_type;
    const struct vk_sync_type *sync_types[3];
    unsigned vm_timeline_syncobj;
    simple_mtx_t vm_ioctl_lock;
    struct { int lock; void *bos; } global_bo_list;
    int log_bo_list_lock, log_bo_list;
};
struct hash_entry { void *key, *data; };
struct hash_table { unsigned count; struct hash_entry entries[64]; };
static struct hash_table *_mesa_pointer_hash_table_create(void *ctx) { return calloc(1, sizeof(struct hash_table)); }
static unsigned _mesa_hash_table_num_entries(struct hash_table *table) { return table->count; }
static void _mesa_hash_table_destroy(struct hash_table *table, void *ctx) { assert(!table->count); free(table); }
static struct hash_entry *_mesa_hash_table_search(struct hash_table *table, void *key)
{
    for (unsigned i = 0; i < table->count; i++) if (table->entries[i].key == key) return &table->entries[i];
    return NULL;
}
static void _mesa_hash_table_insert(struct hash_table *table, void *key, void *data)
{
    assert(table->count < ARRAY_SIZE(table->entries) && !_mesa_hash_table_search(table, key));
    table->entries[table->count++] = (struct hash_entry){key, data};
}
static void _mesa_hash_table_remove_key(struct hash_table *table, void *key)
{
    struct hash_entry *entry = _mesa_hash_table_search(table, key);
    assert(entry);
    *entry = table->entries[--table->count];
}
static enum ac_query_gpu_info_result ac_query_gpu_info(int fd, ac_drm_device *dev, struct radeon_info *info, bool init)
{
    assert(dev == &device);
    ++info_queries;
    if (fail_info) { fail_info = 0; return AC_QUERY_GPU_INFO_FAIL; }
    info->engines = neo ? 4 : 2;
    info->has_timeline_syncobj = true;
    return AC_QUERY_GPU_INFO_SUCCESS;
}
static void *ac_drm_device_get_sync_provider(ac_drm_device *dev) { return dev; }
static struct vk_sync_type vk_drm_syncobj_get_type_from_provider(void *provider)
{ return (struct vk_sync_type){VK_SYNC_FEATURE_TIMELINE, NULL}; }
static struct timeline_sync_type unused_sync;
#define vk_sync_timeline_get_type(type) unused_sync
static int ac_drm_cs_create_syncobj2(ac_drm_device *dev, int flags, unsigned *out)
{ ++sync_objects; *out = sync_objects; return 0; }
static void ac_drm_cs_destroy_syncobj(ac_drm_device *dev, unsigned handle) { --sync_objects; }
#define radv_amdgpu_bo_init_functions(ws) ((void)(ws))
#define radv_amdgpu_cs_init_functions(ws) ((void)(ws))
#define radv_amdgpu_winsys_query_value NULL
#define radv_amdgpu_winsys_read_registers NULL
#define radv_amdgpu_winsys_query_gpuvm_fault NULL
#define radv_amdgpu_winsys_get_fd NULL
#define radv_amdgpu_winsys_get_sync_types NULL
#define radv_amdgpu_winsys_get_sync_provider NULL
#define vk_drm_syncobj_copy_payloads NULL
#define radv_amdgpu_winsys_reserve_vmid NULL
#define radv_amdgpu_winsys_unreserve_vmid NULL

/* INSERT RADV FUNCTIONS */

static pthread_barrier_t barrier;
static void *worker(void *arg)
{
    uint32_t major, minor;
    ac_drm_device *dev;
    for (unsigned n = 0; n < 2000; n++) {
        assert(!ac_drm_device_initialize(-1, false, &major, &minor, &dev));
        assert(major == 3 && minor == 61 && dev == &device);
        pthread_barrier_wait(&barrier);
        ac_drm_device_deinitialize(dev);
        pthread_barrier_wait(&barrier);
    }
    return NULL;
}

int main(void)
{
    uint32_t major, minor;
    ac_drm_device *dev;
    struct radeon_winsys *a, *b, *c;
    struct radeon_info info;
    fail_create = 1;
    assert(ac_drm_device_initialize(-1, false, &major, &minor, &dev) == -ENOMEM);
    assert(!ps4_shared_device && !ps4_shared_users);
    assert(!radv_amdgpu_winsys_create(-1, 0, 0, false, &a));
    neo = 0;
    assert(!radv_amdgpu_winsys_create(-1, 0, 0, false, &b));
    a->query_info(a, &info); assert(info.engines == 4);
#ifdef __PS4__
    b->query_info(b, &info); assert(info.engines == 2);
    assert(a != b && ps4_shared_users == 2 && winsyses->count == 2);
    neo = 1;
    assert(!radv_amdgpu_winsys_create(-1, RADV_DEBUG_NO_IB_CHAINING, RADV_PERFTEST_NO_SAM, false, &c));
    c->query_info(c, &info); assert(info.engines == 4);
    assert(c != a && c != b && ps4_shared_users == 3 && info_queries == 3);
    assert(!((struct radv_amdgpu_winsys *)c)->chain_ib);
    assert(((struct radv_amdgpu_winsys *)a)->chain_ib);
    fail_info = 1;
    struct radeon_winsys *failed = NULL;
    assert(radv_amdgpu_winsys_create(-1, 0, 0, false, &failed) == VK_ERROR_INITIALIZATION_FAILED);
    assert(!failed && ps4_shared_users == 3 && winsyses->count == 3);
    b->destroy(b); assert(!ends && winsyses->count == 2);
    a->query_info(a, &info); assert(info.engines == 4);
    a->destroy(a); assert(!ends && winsyses->count == 1);
    c->query_info(c, &info); assert(info.engines == 4);
    c->destroy(c);
#else
    /* Ordinary amdgpu builds still reuse the device-cookie entry. */
    assert(a == b && ps4_shared_users == 1 && winsyses->count == 1 && info_queries == 1);
    a->destroy(a); assert(!ends && winsyses->count == 1);
    b->destroy(b);
#endif
    assert(ends == 1 && !ps4_shared_users && !winsyses && !sync_objects && creates == 2);
    neo = 0;
    assert(!radv_amdgpu_winsys_create(-1, 0, 0, false, &a));
    a->query_info(a, &info); assert(info.engines == 2);
    a->destroy(a); assert(ends == 2 && !winsyses && creates == 2);
    assert(logs == 0); /* Quiet success paths must not write diagnostics. */
    trace = 1;
    assert(!ac_drm_device_initialize(-1, false, &major, &minor, &dev));
    assert(logs == 1 && ps4_shared_users == 1);
    ac_drm_device_deinitialize(dev);
    trace = 0;
    int before = ends;
    pthread_t threads[8];
    pthread_barrier_init(&barrier, NULL, 8);
    for (unsigned i = 0; i < 8; i++) assert(!pthread_create(&threads[i], NULL, worker, NULL));
    for (unsigned i = 0; i < 8; i++) assert(!pthread_join(threads[i], NULL));
    pthread_barrier_destroy(&barrier);
    assert(creates == 2 && ends == before + 2000 && !ps4_shared_users && logs == 1);
    puts("PASS: policy snapshots, config isolation, hash removal, failure cleanup, quiet/trace and 16000 concurrent acquires");
}
