#!/usr/bin/env python3
"""OrbisDesk (PEAK, experimental, off by default): GPU buffers may borrow the PS4's mini-app memory pool.

AKA "download more RAM". Turning this on does not literally download RAM, but it is the closest a PS4 gets.

A base PS4 keeps three direct memory pools: /dev/dmem1 is the game's (4608 MB here), /dev/dmem0 holds 768 MB kept
for mini apps (the browser, the Store, Spotify) and is completely free while none runs, /dev/dmem2 is empty. On a
long PEAK session the game pool runs out or is split into small runs: a 178962432-byte image (Unity's 4096x4096
RGBAHalf with mips) was refused even as 1 MB pieces (patch-crema-pieces.py) with the largest free run at 14-24 MB,
and Unity crashed on the null result. PeakMemDiet 1.9.x showed from inside the game that the mini-app allocate
(ioctl 0xc0288010 on /dev/dmem0, libkernel's sceKernelAllocateDirectMemoryForMiniApp) succeeds for a game process,
up to 256 MB at once, mapped CPU+GPU read-write (mmap with the PS4 protection bits on the dmem0 descriptor); the
kernel charges it to the game's own budget (5248 MB, of which PEAK uses at most about 4.5 GB).

With /data/orbisdesk/minipool.on present (Steam Big Picture: Settings, "Extra 700 MB of RAM patch"):

  - Borrow first (the reserve): while the game pool has less than 4096 MB free, which is soon after a game starts,
    every new GPU buffer of 1 MB or more is taken from dmem0 first, until dmem0 is full; then the game pool is used
    as before. The game-pool memory this spares is what Wine (whose commits of 1 MiB or more are game-pool direct
    memory too, W175) and the rest of the game get. The first version borrowed only once the game pool had no room
    left at all: by then Wine had nothing left either ("WINE VM commit_backing ... no memory", PEAK run-0038). The
    second kept a 512 MB reserve, which a game whose large graphics allocations all come before that point never
    used in time (Egging On: main pool full with 315 MB of dmem0 still free; with 4096 it reached 5108 MB instead of
    4849). "reserve_mb=N" in the switch file sets the reserve (0 turns it off: borrow only when nothing else fits).
    The game pool's free bytes come from a walk of its allocated ranges (sceKernelDirectMemoryQuery, as
    platform/ps4/pw_wine_memory.c), at most every 250 ms; what Crema takes from the game pool in between is subtracted.
    A buffer taken for the reserve must get the memory type it asked for: garlic (write-combined, the GPU's fast
    path) works on dmem0 on a base PS4, FW 9.00 (run-0005), but is untested elsewhere, and a texture silently put in onion memory could make the GPU slower; if dmem0
    refuses garlic, buffers stay in the game pool as before and it is logged once.
  - The last resort (the first version): a buffer that does not fit in the game pool (after the quarantine release
    and the pieces, as before) is taken from dmem0: each piece tries the game pool first, then dmem0 at the same size,
    before halving; a buffer under 2 MB, or one the pieces could not place, tries one dmem0 range. Here onion memory is
    accepted when garlic is refused: slower beats crashing.

The switch is looked at again at most once a second (third version): games run in OrbisDesk's own process, whose
first GPU buffer comes at boot, so reading it once meant the setting only applied after restarting OrbisDesk.

A dmem0 buffer is always a pieced buffer (one piece or more), so every mapping goes through ps4_pw_map, and each
piece remembers its pool. Nothing changes while the file is absent, or while the game pool has room.

What the borrowed memory shows as: Windows' memory status (GlobalMemoryStatusEx, MangoHud's RAM) counts dmem0 too
once the kernel's limit was raised (platform/ps4/pw_wine_memory.c): 640 MB more in total, and what is borrowed as used.

Giving it back:
  - freeing a buffer releases its dmem0 pieces, as the game pool's (and a winsys that ends frees what it can,
    patch-crema-release.py);
  - nothing is released at exit or after a crash: the kernel takes a process's dmem0 ranges back when it ends, once
    nothing can write to them. PEAK crashed holding 571 MB (run-0052) and the next start found the same free ranges as
    the start before it. Releasing at exit could hand a range on while the GPU still wrote to it, and releasing a dead
    process's ranges could free memory another process had been given since.
"radv/ps4: minipool: ..." log lines give the setting and reserve, each borrow (the first 64), and when the game pool
goes below or back above the reserve.

Run by tools/vk-h0/build-mesa.sh (VARIANT=wine) after patch-crema-pieces.py, on the Mesa tree's ac_ps4_drm.c.
"""
import argparse, pathlib
parser = argparse.ArgumentParser(); parser.add_argument('source', type=pathlib.Path)
path = parser.parse_args().source
text = path.read_text()
marker = '/* OrbisDesk: mini-app pool (see'
if marker in text:
    raise SystemExit(0)
if '/* OrbisDesk: GPU buffer pieces */' not in text:
    raise SystemExit('patch-crema-minipool: run patch-crema-pieces.py first')

HELPERS = r'''
/* OrbisDesk: mini-app pool (see tools/vk-h0/patch-crema-minipool.py). "Download more RAM": /dev/dmem0. */

#define PS4_MP_SWITCH "/data/orbisdesk/minipool.on"
#define PS4_MP_POOL_BYTES (768ull << 20)
#define PS4_MP_RESERVE_DEFAULT_MB 4096ull

int sceKernelDirectMemoryQuery(off_t offset, int flags, void *info, size_t info_size);

/* a raw FreeBSD system call: the result, or -errno (carry set) */
static long
ps4_mp_sys(long n, long a1, long a2, long a3, long a4, long a5, long a6)
{
   register long r10 __asm__("r10") = a4;
   register long r8 __asm__("r8") = a5;
   register long r9 __asm__("r9") = a6;
   long ret;
   unsigned char cf;
   __asm__ volatile("syscall\n\tsetc %1"
                    : "=a"(ret), "=q"(cf), "+r"(r10), "+r"(r8), "+r"(r9)
                    : "a"(n), "D"(a1), "S"(a2), "d"(a3)
                    : "rcx", "r11", "memory", "cc");
   return cf ? -ret : ret;
}

static pthread_mutex_t ps4_mp_lock = PTHREAD_MUTEX_INITIALIZER;
static int ps4_mp_state = -1; /* -1 not looked at yet, 0 off, 1 on */
static long ps4_mp_fd = -1;
static uint64_t ps4_mp_bytes; /* borrowed now (atomic) */
static uint64_t ps4_mp_reserve = PS4_MP_RESERVE_DEFAULT_MB << 20; /* game-pool bytes kept for everything else */
static bool ps4_mp_garlic_refused;

static long
ps4_mp_open(void)
{
   if (ps4_mp_fd < 0) {
      const long fd = ps4_mp_sys(5, (long)"/dev/dmem0", 2 /* O_RDWR */, 0, 0, 0, 0);
      if (fd >= 0)
         ps4_mp_fd = fd;
   }
   return ps4_mp_fd;
}

/* largest free run of dmem0 within [start, end); -errno */
static int64_t
ps4_mp_free_run(long fd, uint64_t start, uint64_t end, off_t *at)
{
   uint64_t q[4] = {start, end, PS4_PAGE, 0};
   const long r = ps4_mp_sys(54, fd, (long)0xc0208016ul, (long)q, 0, 0, 0);
   if (r < 0)
      return r;
   if (at)
      *at = (off_t)q[0];
   return (int64_t)q[3];
}

/* what is borrowed from dmem0 now, for the on-screen RAM figure (native/hw_overlay.c, a weak reference) */
uint64_t pw_minipool_borrowed_bytes(void);
uint64_t
pw_minipool_borrowed_bytes(void)
{
   return __atomic_load_n(&ps4_mp_bytes, __ATOMIC_RELAXED);
}

/* one range of dmem0; 0 or -errno. exact: only the type asked for (else onion when that is refused) */
static int
ps4_mp_alloc(uint64_t len, uint64_t align, int type, bool exact, off_t *phys)
{
   const long fd = ps4_mp_open();
   if (fd < 0)
      return (int)fd;
   long r = -1;
   /* garlic (write-combined) works on this pool on a base PS4, FW 9.00; elsewhere it is untested */
   for (int t = type;; t = 0) {
      uint64_t q[5] = {0, PS4_MP_POOL_BYTES, len, align, (uint64_t)(uint32_t)t};
      r = ps4_mp_sys(54, fd, (long)0xc0288010ul, (long)q, 0, 0, 0);
      if (r >= 0) {
         *phys = (off_t)q[0];
         __atomic_add_fetch(&ps4_mp_bytes, len, __ATOMIC_RELAXED);
         return 0;
      }
      if (t == 0 || exact)
         break;
   }
   return (int)r;
}

static int
ps4_mp_release(off_t phys, uint64_t len)
{
   const long fd = ps4_mp_open();
   if (fd < 0)
      return (int)fd;
   uint64_t q[2] = {(uint64_t)phys, len};
   const long r = ps4_mp_sys(54, fd, (long)0x80108002ul, (long)q, 0, 0, 0);
   if (r >= 0)
      __atomic_sub_fetch(&ps4_mp_bytes, len, __ATOMIC_RELAXED);
   return (int)r;
}

/* maps len bytes of dmem0 at phys to *addr (MAP_SHARED, plus PS4_MAP_FIXED from flags); 0 or -errno */
static int
ps4_mp_map(void **addr, uint64_t len, int prot, int flags, off_t phys)
{
   const long fd = ps4_mp_open();
   if (fd < 0)
      return (int)fd;
   const long a = ps4_mp_sys(477, (long)*addr, (long)len, prot, 1 /* MAP_SHARED */ | (flags & PS4_MAP_FIXED), fd,
                             (long)phys);
   if (a < 0 && a > -4096)
      return (int)a;
   *addr = (void *)a;
   return 0;
}

/* reads the switch file (and its reserve_mb=); logs when the setting changes. Games run in OrbisDesk's own
 * process (PWGUEST), whose first GPU buffer comes at boot, long before a game starts, so the switch is read again
 * (at most once a second) instead of once: the first version read it only at boot, and turning the setting on in
 * Steam Big Picture did nothing until OrbisDesk restarted (run-0041: "minipool set=1", then PEAK's 178962432-byte
 * image failed with "0 from dmem0" and Unity crashed on the null result). */
static void
ps4_mp_read_switch(void)
{
   struct stat st;
   int on = stat(PS4_MP_SWITCH, &st) == 0;
   uint64_t reserve = PS4_MP_RESERVE_DEFAULT_MB << 20;
   if (on) {
      FILE *sw = fopen(PS4_MP_SWITCH, "r");
      if (sw) {
         char line[64];
         unsigned long long mb;
         while (fgets(line, sizeof(line), sw))
            if (sscanf(line, "reserve_mb=%llu", &mb) == 1)
               reserve = MIN2(mb, 4096ull) << 20;
         fclose(sw);
      }
   }
   const long fd = on ? ps4_mp_open() : -1;
   if (on && fd < 0)
      on = 0;
   pthread_mutex_lock(&ps4_mp_lock);
   const int was = ps4_mp_state;
   const uint64_t reserve_was = ps4_mp_reserve;
   ps4_mp_reserve = reserve;
   __atomic_store_n(&ps4_mp_state, on, __ATOMIC_RELEASE);
   pthread_mutex_unlock(&ps4_mp_lock);
   if (on && (was != 1 || reserve != reserve_was)) {
      off_t at = 0;
      const int64_t run = ps4_mp_free_run(fd, 0, PS4_MP_POOL_BYTES, &at);
      ps4_log("radv/ps4: minipool: on (" PS4_MP_SWITCH "): GPU buffers of 1 MB or more go to /dev/dmem0 while the "
              "game pool has under %llu MB free, and any buffer the game pool can't fit (largest free run %lld MB)\n",
              (unsigned long long)(reserve >> 20), (long long)(run > 0 ? run >> 20 : run));
   } else if (!on && was == 1) {
      ps4_log("radv/ps4: minipool: off: no new borrowing (%llu MB still borrowed goes back as it is freed)\n",
              (unsigned long long)(__atomic_load_n(&ps4_mp_bytes, __ATOMIC_RELAXED) >> 20));
   } else if (was < 0 && stat(PS4_MP_SWITCH, &st) && errno == ENOENT) {
      ps4_log("radv/ps4: minipool: off (" PS4_MP_SWITCH " absent); looked at again each second\n");
   }
}

static bool
ps4_mp_enabled(void)
{
   static pthread_once_t once = PTHREAD_ONCE_INIT;
   static int64_t checked_ns;
   pthread_once(&once, ps4_mp_read_switch);
   const int64_t now = os_time_get_nano();
   int64_t last = __atomic_load_n(&checked_ns, __ATOMIC_RELAXED);
   if (now - last > 1000000000ll &&
       __atomic_compare_exchange_n(&checked_ns, &last, now, false, __ATOMIC_RELAXED, __ATOMIC_RELAXED))
      ps4_mp_read_switch();
   return __atomic_load_n(&ps4_mp_state, __ATOMIC_ACQUIRE) == 1;
}

/* the first 64 borrows and, counted apart, the first 64 refusals with dmem0's error and largest free run: EAGAIN
 * (35) is both a full dmem0 and a spent direct-memory limit; the largest free run tells them apart (run-0005:
 * 475 MB borrowed, then a 3.9 MB buffer refused, and the 64 log lines were already spent on borrows) */
static void
ps4_mp_logged(const char *what, uint64_t len, int r)
{
   static unsigned borrowed, refused;
   const uint64_t now = __atomic_load_n(&ps4_mp_bytes, __ATOMIC_RELAXED) >> 20;
   if (!r) {
      if (borrowed++ < 64)
         ps4_log("radv/ps4: minipool: %s %llu bytes from dmem0: borrowed (%llu MB borrowed now)\n", what,
                 (unsigned long long)len, (unsigned long long)now);
      return;
   }
   if (refused++ >= 64)
      return;
   const long fd = ps4_mp_open();
   off_t at = 0;
   const int64_t run = fd >= 0 ? ps4_mp_free_run(fd, 0, PS4_MP_POOL_BYTES, &at) : fd;
   ps4_log("radv/ps4: minipool: %s %llu bytes from dmem0: refused, error %d%s (%llu MB borrowed now, dmem0 largest "
           "free run %lld MB)\n", what, (unsigned long long)len, -r,
           -r == 35 ? " EAGAIN: no room in the pool, or the direct-memory limit" : -r == 12 ? " ENOMEM: the pool is full" : "",
           (unsigned long long)now, (long long)(run > 0 ? run >> 20 : run));
}

/* the game pool's free bytes: its size minus what its allocated ranges cover, or -1 when the walk did not finish.
 * The same walk as platform/ps4/pw_wine_memory.c (pw_direct_allocated), with its two readings of a record's end. */
static int64_t
ps4_mp_game_free(void)
{
   const uint64_t size = (uint64_t)sceKernelGetDirectMemorySize();
   struct {
      off_t start, end;
      int32_t type;
   } q;
   off_t offset = 0, last_start = -1, last_end = -1;
   int inclusive = 0;
   unsigned ranges = 0, n;
   uint64_t allocated = 0;
   for (n = 0; n < 65536 && (uint64_t)offset < size; n++) {
      const int rc = sceKernelDirectMemoryQuery(offset, 1 /* find next */, &q, sizeof(q));
      if (rc == (int)0x8002000d)
         return allocated <= size ? (int64_t)(size - allocated) : -1; /* no allocated range after offset */
      if (rc)
         return -1;
      if (q.start == last_start && q.end == last_end && !inclusive && q.end == offset) {
         inclusive = 1; /* the query at a record's end returned that record: ends are its last byte */
         allocated += ranges;
         offset = q.end + 1;
         continue;
      }
      off_t to = inclusive ? q.end + 1 : q.end;
      if (to <= q.start || to <= offset)
         return -1;
      const off_t from = q.start > offset ? q.start : offset;
      if ((uint64_t)from >= size)
         break;
      if ((uint64_t)to > size)
         to = (off_t)size;
      allocated += (uint64_t)(to - from);
      last_start = q.start;
      last_end = q.end;
      offset = to;
      ranges++;
   }
   if (n == 65536 && (uint64_t)offset < size)
      return -1;
   return allocated <= size ? (int64_t)(size - allocated) : -1;
}

static int64_t ps4_mp_walk_ns, ps4_mp_walk_free = -1;
static uint64_t ps4_mp_game_since; /* game-pool bytes Crema took since the last walk */
static int ps4_mp_low_state = -1;

static void
ps4_mp_game_took(uint64_t len)
{
   __atomic_add_fetch(&ps4_mp_game_since, len, __ATOMIC_RELAXED);
}

/* whether the game pool is below the reserve (walked at most every 250 ms) */
static bool
ps4_mp_game_low(void)
{
   if (!ps4_mp_reserve)
      return false;
   const int64_t now = os_time_get_nano();
   pthread_mutex_lock(&ps4_mp_lock);
   const bool stale = !ps4_mp_walk_ns || now - ps4_mp_walk_ns > 250000000ll;
   if (stale)
      ps4_mp_walk_ns = now; /* one thread walks; the others use the last figure meanwhile */
   pthread_mutex_unlock(&ps4_mp_lock);
   if (stale) {
      const int64_t f = ps4_mp_game_free();
      pthread_mutex_lock(&ps4_mp_lock);
      ps4_mp_walk_free = f;
      __atomic_store_n(&ps4_mp_game_since, 0, __ATOMIC_RELAXED);
      pthread_mutex_unlock(&ps4_mp_lock);
      static unsigned failed;
      if (f < 0 && failed++ < 4)
         ps4_log("radv/ps4: minipool: the game pool's free memory could not be read: no reserve now (borrowing "
                 "only when nothing else fits)\n");
   }
   pthread_mutex_lock(&ps4_mp_lock);
   const int64_t f = ps4_mp_walk_free;
   const uint64_t since = __atomic_load_n(&ps4_mp_game_since, __ATOMIC_RELAXED);
   const bool low = f >= 0 && (uint64_t)f < ps4_mp_reserve + since;
   const int was = ps4_mp_low_state;
   ps4_mp_low_state = low;
   pthread_mutex_unlock(&ps4_mp_lock);
   static unsigned changes;
   if (was != (int)low && (was >= 0 || low) && changes++ < 64)
      ps4_log("radv/ps4: minipool: game pool %s the %llu MB reserve (about %lld MB free, %llu MB borrowed now)\n",
              low ? "below" : "back above", (unsigned long long)(ps4_mp_reserve >> 20),
              (long long)(f >= 0 && (uint64_t)f > since ? (f - (int64_t)since) >> 20 : 0),
              (unsigned long long)(__atomic_load_n(&ps4_mp_bytes, __ATOMIC_RELAXED) >> 20));
   return low;
}

/* the reserve: below it, a buffer of 1 MB or more is one dmem0 range of exactly its memory type; 0 when taken */
static int
ps4_mp_prefer(struct amdgpu_bo *bo, uint64_t align, int type)
{
   const uint64_t len = bo->size + PS4_TAIL;
   if (len < PS4_PW_PIECE_MIN || !ps4_mp_enabled() || ps4_mp_garlic_refused || !ps4_mp_game_low())
      return -1;
   off_t phys;
   const int r = ps4_mp_alloc(len, align, type, true, &phys);
   if (r) {
      if (r == -22 /* EINVAL: the type */ && type != 0 && !ps4_mp_garlic_refused) {
         ps4_mp_garlic_refused = true;
         ps4_log("radv/ps4: minipool: dmem0 refuses memory type %d (garlic): no reserve, buffers stay in the game "
                 "pool and borrow (as onion) only when nothing else fits\n", type);
      } else {
         ps4_mp_logged("reserve: bo of", bo->size, r);
      }
      return -1;
   }
   struct ps4_pw_piece *p = calloc(1, sizeof(*p));
   if (!p) {
      ps4_mp_release(phys, len);
      return -1;
   }
   *p = (struct ps4_pw_piece){.phys = phys, .len = len, .pool = 1};
   bo->pw_pieces = p;
   bo->pw_npieces = 1;
   bo->phys = phys;
   ps4_mp_logged("reserve: bo of", bo->size, 0);
   return 0;
}
'''

edits = [
    # each piece remembers its pool
    ('''struct ps4_pw_piece {
   off_t phys;
   uint64_t len;
};
#define PS4_PW_PIECES_FROM 0x200000ull /* buffers smaller than this stay one range */
#define PS4_PW_PIECE_MIN 0x100000ull
#define PS4_PW_PIECES_MAX 1024u
''', '''struct ps4_pw_piece {
   off_t phys;
   uint64_t len;
   int pool; /* OrbisDesk: mini-app pool: 0 the game's (libkernel), 1 /dev/dmem0 */
};
#define PS4_PW_PIECES_FROM 0x200000ull /* buffers smaller than this stay one range */
#define PS4_PW_PIECE_MIN 0x100000ull
#define PS4_PW_PIECES_MAX 1024u
''' + HELPERS),
    # releasing a piece goes to its pool
    ('''   for (unsigned i = 0; i < n; i++)
      sceKernelReleaseDirectMemory(p[i].phys, p[i].len);
''', '''   for (unsigned i = 0; i < n; i++) {
      if (p[i].pool) {
         const int rr = ps4_mp_release(p[i].phys, p[i].len);
         if (rr)
            ps4_log("radv/ps4: minipool: giving back %#llx bytes at %#llx failed (%d)\\n",
                    (unsigned long long)p[i].len, (unsigned long long)p[i].phys, rr);
      } else {
         sceKernelReleaseDirectMemory(p[i].phys, p[i].len);
      }
   }
'''),
    # a piece tries dmem0 at the same size before halving
    ('''      off_t phys;
      r = sceKernelAllocateDirectMemory(0, sceKernelGetDirectMemorySize(), want, align, type, &phys);
      if (r) {
         if (chunk / 2 < min)
            break;
         chunk /= 2;
         continue;
      }
      p[n].phys = phys;
      p[n].len = want;
      n++;
''', '''      off_t phys;
      int pool = 0;
      r = sceKernelAllocateDirectMemory(0, sceKernelGetDirectMemorySize(), want, align, type, &phys);
      if (r && ps4_mp_enabled() && !ps4_mp_alloc(want, align, type, false, &phys)) {
         r = 0;
         pool = 1;
      }
      if (r) {
         if (chunk / 2 < min)
            break;
         chunk /= 2;
         continue;
      }
      p[n].phys = phys;
      p[n].len = want;
      p[n].pool = pool;
      n++;
'''),
    # mapping a piece goes to its pool
    ('''         r = sceKernelMapDirectMemory(&at, hi - lo, prot, PS4_MAP_FIXED, b->pw_pieces[i].phys + (lo - start),
                                      PS4_PAGE);
''', '''         r = b->pw_pieces[i].pool
                ? ps4_mp_map(&at, hi - lo, prot, PS4_MAP_FIXED, b->pw_pieces[i].phys + (lo - start))
                : sceKernelMapDirectMemory(&at, hi - lo, prot, PS4_MAP_FIXED, b->pw_pieces[i].phys + (lo - start),
                                           PS4_PAGE);
'''),
    # the last try: one dmem0 range, as a buffer of one piece
    ('''   if (r) {
      ps4_log("radv/ps4: allocating %llu bytes of direct memory failed (%#x)\\n",
              (unsigned long long)bo->size, r);
''', '''   if (r && ps4_mp_enabled()) {
      off_t phys;
      const int mr = ps4_mp_alloc(bo->size + PS4_TAIL, align, type, false, &phys);
      if (!mr && (bo->pw_pieces = calloc(1, sizeof(*bo->pw_pieces)))) {
         bo->pw_pieces[0] = (struct ps4_pw_piece){.phys = phys, .len = bo->size + PS4_TAIL, .pool = 1};
         bo->pw_npieces = 1;
         bo->phys = phys;
         r = 0;
      } else if (!mr) {
         ps4_mp_release(phys, bo->size + PS4_TAIL);
      }
      ps4_mp_logged("bo of", bo->size, mr);
   }
   if (r) {
      ps4_log("radv/ps4: allocating %llu bytes of direct memory failed (%#x)\\n",
              (unsigned long long)bo->size, r);
'''),
    # the pieces' report says how many came from dmem0
    ('''      if (logged++ < 32)
         ps4_log("radv/ps4: bo of %llu bytes %s %u pieces (no single free range: %#x)\\n",
                 (unsigned long long)bo->size, r ? "did not fit in" : "in", bo->pw_npieces, single);
''', '''      unsigned borrowed = 0;
      for (unsigned i = 0; !r && i < bo->pw_npieces; i++)
         borrowed += bo->pw_pieces[i].pool;
      if (logged++ < 32 || borrowed)
         ps4_log("radv/ps4: bo of %llu bytes %s %u pieces, %u from dmem0 (no single free range: %#x)\\n",
                 (unsigned long long)bo->size, r ? "did not fit in" : "in", bo->pw_npieces, borrowed, single);
'''),
    # the switch is read with the first buffer; below the reserve dmem0 is tried first
    ('''   simple_mtx_lock(&dev->lock);
   ps4_run_deferred(dev);
   simple_mtx_unlock(&dev->lock);
   int r = sceKernelAllocateDirectMemory(0, sceKernelGetDirectMemorySize(), bo->size + PS4_TAIL,
''', '''   (void)ps4_mp_enabled(); /* OrbisDesk: mini-app pool: reads the switch */
   simple_mtx_lock(&dev->lock);
   ps4_run_deferred(dev);
   simple_mtx_unlock(&dev->lock);
   /* OrbisDesk: mini-app pool: below the reserve, dmem0 first (else -1 and the game pool as before) */
   int r = ps4_mp_prefer(bo, align, type);
   if (r)
      r = sceKernelAllocateDirectMemory(0, sceKernelGetDirectMemorySize(), bo->size + PS4_TAIL,
'''),
    # what Crema takes from the game pool counts against the last walk's figure
    ('''   simple_mtx_lock(&dev->lock);
   if (dev->num_bos + 1 >= dev->bos_cap) {
''', '''   if (ps4_mp_state == 1) { /* OrbisDesk: mini-app pool: the game-pool part of this buffer */
      uint64_t game = bo->pw_npieces ? 0 : bo->size + PS4_TAIL;
      for (unsigned i = 0; i < bo->pw_npieces; i++)
         game += bo->pw_pieces[i].pool ? 0 : bo->pw_pieces[i].len;
      ps4_mp_game_took(game);
   }
   simple_mtx_lock(&dev->lock);
   if (dev->num_bos + 1 >= dev->bos_cap) {
'''),
]
for old, new in edits:
    if text.count(old) != 1:
        raise SystemExit('patch-crema-minipool: unexpected context (%d matches): %s' % (text.count(old), old[:70]))
    text = text.replace(old, new, 1)
path.write_text(text)
print('crema minipool', path)
