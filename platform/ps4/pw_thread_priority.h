/* SPDX-License-Identifier: LGPL-2.1-or-later */
#ifndef PW_THREAD_PRIORITY_H
#define PW_THREAD_PRIORITY_H
#include <stdint.h>
/* thread_prio=1: which console priority a Windows thread gets (applied by pw_wine_threads.c).
 *
 * The console runs the ready thread with the smallest number first and gives the others nothing until it waits, and
 * the desktop, the server and every game share one process. So:
 *  - No thread goes below normal. A lower one can hold a lock of the process (heap, driver, a game's own) while
 *    normal threads that wait for it keep every core; Windows gets out of that by boosting, the console does not.
 *  - At most PW_PRIO_RAISED threads of all programs together are above normal, so with PW_PRIO_CORES cores or more
 *    the normal threads always keep some. Time-critical threads come first, then the oldest.
 *  - No one is raised while any thread is kept on fewer than PW_PRIO_CORES cores: it could be behind raised ones.
 *  - The threads all programs wait for (server, audio, input, presenting) are above every raised thread. RADV's
 *    submission thread already was, at 650 (native/wine_vk_runtime.c).
 *  - The process's priority class is not used: one server process holds every program, so it would move them all. */
enum {
    PW_PRIO_SERVICE=670, PW_PRIO_CRITICAL=690, PW_PRIO_HIGH=695, PW_PRIO_NORMAL=700,
    PW_PRIO_RAISED=2, PW_PRIO_CORES=4
};
enum {PW_PRIO_SERVER=1, PW_PRIO_INPUT=2, PW_PRIO_AUDIO=3, PW_PRIO_PRESENT=4};
struct pw_prio_thread {
    int base;             /* Windows priority relative to the process */
    int rank;             /* pw_prio_rank(base) */
    int level;            /* console priority set last; 0: never set */
    unsigned char service, bound;  /* bound: kept on fewer than PW_PRIO_CORES cores */
};
struct pw_prio_pick {uint64_t token[PW_PRIO_RAISED];int rank[PW_PRIO_RAISED];int blocked;};

/* 2: THREAD_PRIORITY_TIME_CRITICAL; 1: ABOVE_NORMAL and HIGHEST (up to 6 in a realtime process); 0: normal and below */
static inline int pw_prio_rank(int base) {return base>=15?2:base>=1?1:0;}

/* keeps the best PW_PRIO_RAISED threads seen; tokens grow with each new thread and are never 0 */
static inline void pw_prio_consider(struct pw_prio_pick *pick,const struct pw_prio_thread *thread,uint64_t token)
{
    int rank=thread->rank;
    if(thread->bound)pick->blocked=1;
    if(!rank||thread->service)return;
    for(int i=0;i<PW_PRIO_RAISED;i++)
        if(rank>pick->rank[i]||(rank==pick->rank[i]&&token<pick->token[i])) {
            const uint64_t other=pick->token[i];const int other_rank=pick->rank[i];
            pick->token[i]=token;pick->rank[i]=rank;token=other;rank=other_rank;
            if(!rank)return;
        }
}
static inline int pw_prio_level(const struct pw_prio_pick *pick,const struct pw_prio_thread *thread,uint64_t token)
{
    if(thread->service)return PW_PRIO_SERVICE;
    if(!pick->blocked)for(int i=0;i<PW_PRIO_RAISED;i++)
        if(pick->rank[i]&&pick->token[i]==token)return pick->rank[i]==2?PW_PRIO_CRITICAL:PW_PRIO_HIGH;
    return PW_PRIO_NORMAL;
}
#endif
