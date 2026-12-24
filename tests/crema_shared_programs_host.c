/* SPDX-License-Identifier: MIT */
/* Included around the transformed Crema functions by test_crema_shared_programs_host.py.
 * The GPU, the kernel's memory calls and the clock's waits are host models. */
#include <assert.h>
#include <errno.h>
#include <pthread.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define MAX2(a, b) ((a) > (b) ? (a) : (b))
#define MIN2(a, b) ((a) < (b) ? (a) : (b))
typedef pthread_mutex_t simple_mtx_t;
#define simple_mtx_lock pthread_mutex_lock
#define simple_mtx_unlock pthread_mutex_unlock
#define DRM_SYNCOBJ_WAIT_FLAGS_WAIT_ALL 1
#define DRM_SYNCOBJ_WAIT_FLAGS_WAIT_FOR_SUBMIT 2
#define DRM_SYNCOBJ_WAIT_FLAGS_WAIT_AVAILABLE 4
#define DRM_SYNCOBJ_CREATE_SIGNALED 1
#define PS4_QUARANTINE_BYTES (96ull << 20)
#define MB (1ull << 20)

struct util_sync_provider { int unused; };
struct ps4_point { uint64_t point, seq; };
struct ps4_syncobj { bool used; struct ps4_point *points; unsigned num_points, max_points; };
struct amdgpu_bo { const void *pw_owner; uint64_t size; bool unmapped; };
typedef struct { struct amdgpu_bo *abo; } ac_drm_bo;
typedef struct amdgpu_va { const void *pw_owner; } *amdgpu_va_handle;
struct ps4_deferred {
   uint64_t seq;
   char op;
   struct amdgpu_bo *bo;
   uint32_t handle;
   uint64_t addr, size;
   struct amdgpu_va *va;
   const void *owner;
};
typedef struct ac_drm_device {
   struct util_sync_provider p;
   simple_mtx_t lock;
   struct ps4_syncobj *syncobjs;
   unsigned num_syncobjs;
   uint64_t fence, last_seq, bo_bytes;
   struct ps4_deferred *deferred;
   unsigned num_deferred, deferred_cap, pw_contexts;
   struct ps4_pw_ctx { uint32_t id; const void *owner; } *pw_ctx;
   unsigned pw_ctx_cap;
   uint32_t pw_ctx_last_id;
} ac_drm_device;

static uint64_t ps4_completed(ac_drm_device *dev) { return dev->fence; }
static bool ps4_traced(void) { return false; }
#define ps4_log(...) ((void)0)

/* Time passes only while a wait sleeps; `other` programs submit and finish in the meantime. */
static int64_t now;
static bool other, hung;
static unsigned hangs;
static uint64_t hang_seq;
static int64_t os_time_get_nano(void) { return now += 1000; }
static void ps4_sleep(ac_drm_device *dev)
{
   now += 1000000;
   if (other) {
      dev->last_seq++;
      if (!hung)
         dev->fence = dev->last_seq - 1; /* always one still in flight */
   }
}
static void ps4_report_hang(ac_drm_device *dev, uint64_t seq) { hangs++; hang_seq = seq; }

static unsigned order_errors;
static bool unknown_pending; /* an address range must not go back before the unmap of an unknown owner */
static int ps4_do_unmap(ac_drm_device *dev, struct amdgpu_bo *b, uint32_t handle, uint64_t addr, uint64_t size)
{
   if (b)
      b->unmapped = true;
   else
      unknown_pending = false;
   return 0;
}
static void ps4_do_free(ac_drm_device *dev, struct amdgpu_bo *b)
{
   order_errors += !b->unmapped;
   dev->bo_bytes -= b->size;
   free(b);
}
static void ps4_do_va_free(amdgpu_va_handle va)
{
   order_errors += unknown_pending;
   free(va);
}

/* INSERT CREMA FUNCTIONS */

static int sink, game, second; /* three owners */

static void release(ac_drm_device *dev, const void *owner, unsigned count, uint64_t size)
{
   while (count--) {
      struct amdgpu_bo *bo = calloc(1, sizeof(*bo));
      struct amdgpu_va *va = calloc(1, sizeof(*va));
      bo->size = size;
      dev->bo_bytes += size;
      ac_ps4_bo_set_owner((ac_drm_bo){bo}, owner);
      ac_ps4_va_set_owner(va, owner);
      /* RADV's order */
      ps4_defer(dev, (struct ps4_deferred){.op = 'U', .bo = bo});
      ps4_defer(dev, (struct ps4_deferred){.op = 'F', .bo = bo});
      ps4_defer(dev, (struct ps4_deferred){.op = 'V', .va = va});
   }
}

static uint32_t context(ac_drm_device *dev, const void *owner)
{
   uint32_t id;
   assert(!ac_drm_cs_ctx_create2(dev, 0, &id) && id);
   ac_ps4_ctx_set_owner(dev, id, owner);
   return id;
}

static void finish(ac_drm_device *dev)
{
   assert(!dev->num_deferred && !dev->bo_bytes && !order_errors);
   free(dev->deferred);
   free(dev->pw_ctx);
   for (unsigned i = 0; i < dev->num_syncobjs; i++)
      free(dev->syncobjs[i].points);
   free(dev->syncobjs);
}

static void quarantine(void)
{
   ac_drm_device dev = {.lock = PTHREAD_MUTEX_INITIALIZER};
   const uint32_t compositor = context(&dev, &sink);
   for (unsigned launch = 0; launch < 3; launch++) {
      const uint32_t a = context(&dev, &game), b = context(&dev, &game);
      assert(a != b && a != compositor && b != compositor);
      release(&dev, &game, 300, MB);
      assert(dev.bo_bytes <= PS4_QUARANTINE_BYTES && dev.bo_bytes > PS4_QUARANTINE_BYTES - MB);
      ac_drm_cs_ctx_free(&dev, a);
      assert(dev.bo_bytes); /* it still has a queue */
      ac_drm_cs_ctx_free(&dev, b);
      assert(!dev.bo_bytes && !dev.num_deferred); /* the compositor's queue does not hold it */
      release(&dev, &game, 20, MB); /* vkDestroyDevice's own buffers, after its queues */
      assert(!dev.bo_bytes && !dev.num_deferred);
   }

   /* a program that ends leaves the others' quarantine alone, whatever the order */
   const uint32_t a = context(&dev, &game), b = context(&dev, &second);
   release(&dev, &second, 20, MB);
   release(&dev, &game, 20, MB);
   release(&dev, &second, 20, MB);
   ac_drm_cs_ctx_free(&dev, a);
   assert(dev.bo_bytes == 40 * MB);
   for (unsigned i = 0; i < dev.num_deferred; i++)
      assert(dev.deferred[i].owner == &second);

   /* RADV's check of a queue priority makes and frees a context: it releases nothing */
   uint32_t probe;
   assert(!ac_drm_cs_ctx_create2(&dev, 0, &probe));
   ac_drm_cs_ctx_free(&dev, probe);
   assert(dev.bo_bytes == 40 * MB);
   ac_drm_cs_ctx_free(&dev, 0xffffff); /* unknown: ignored */
   assert(dev.pw_contexts == 2);

   /* not before the GPU has finished */
   dev.last_seq = 7;
   release(&dev, &second, 5, MB);
   ac_drm_cs_ctx_free(&dev, b);
   assert(dev.bo_bytes == 5 * MB);
   dev.fence = 7;
   ps4_run_deferred(&dev);
   assert(!dev.bo_bytes && !dev.num_deferred);

   /* an idle owner's address range does not pass an unmap whose owner is not known */
   struct amdgpu_va *va = calloc(1, sizeof(*va));
   ac_ps4_va_set_owner(va, &game);
   unknown_pending = true;
   ps4_defer(&dev, (struct ps4_deferred){.op = 'U'});
   ps4_defer(&dev, (struct ps4_deferred){.op = 'V', .va = va});
   assert(dev.num_deferred == 2 && unknown_pending);
   /* the last queue goes: both run, the unmap first */
   ac_drm_cs_ctx_free(&dev, compositor);
   assert(!unknown_pending);
   finish(&dev);
}

static int wait_on(ac_drm_device *dev, uint32_t handle, uint64_t *point)
{
   hangs = 0;
   return ps4_wait_common(dev, &handle, point, 1, now + 5000000000ll,
                          DRM_SYNCOBJ_WAIT_FLAGS_WAIT_ALL | DRM_SYNCOBJ_WAIT_FLAGS_WAIT_FOR_SUBMIT, NULL);
}

static void waits(void)
{
   ac_drm_device dev = {.lock = PTHREAD_MUTEX_INITIALIZER};
   uint32_t binary, timeline;
   uint64_t point = 5;
   assert(!ps4_create(&dev.p, 0, &binary) && !ps4_create(&dev.p, 0, &timeline));
   other = true;
   /* nobody submitted this work; another program is busy */
   assert(wait_on(&dev, binary, NULL) == -ETIME && !hangs);
   assert(wait_on(&dev, timeline, &point) == -ETIME && !hangs);
   ps4_add_point(&dev.syncobjs[timeline], 4, dev.last_seq); /* an earlier point */
   assert(wait_on(&dev, timeline, &point) == -ETIME && !hangs);
   /* submitted and finished */
   ps4_add_point(&dev.syncobjs[binary], 0, ++dev.last_seq);
   assert(!wait_on(&dev, binary, NULL) && !hangs);
   /* submitted, and the GPU stopped */
   hung = true;
   const uint64_t stuck = ++dev.last_seq;
   ps4_add_point(&dev.syncobjs[binary], 0, stuck);
   ps4_add_point(&dev.syncobjs[timeline], 5, stuck);
   ps4_add_point(&dev.syncobjs[timeline], 6, ++dev.last_seq);
   assert(wait_on(&dev, binary, NULL) == -ETIME && hangs && hang_seq == stuck);
   assert(wait_on(&dev, timeline, &point) == -ETIME && hangs && hang_seq == stuck);
   other = hung = false;
   finish(&dev);
}

int main(void)
{
   quarantine();
   waits();
   puts("PASS: each program's quarantine, release order, context ids and hang reports");
   return 0;
}
