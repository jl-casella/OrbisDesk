/* SPDX-License-Identifier: LGPL-2.1-or-later */
/* A mutex whose owner cannot be ended or suspended by Wine while it holds it.
 *
 * 07.98 run-0058 (PS4 Pro): a second GTA IV of the same session was closed, its threads were ended, and the picture and
 * the pointer never moved again: both waited for a mutex and no thread was left to release it. Wine ends a thread with
 * SIGQUIT wherever it is, also inside the screen's own code; under Wine the whole process goes away then, here it stays.
 * SIGUSR1 (suspend) has the same problem while the suspender waits for the same lock.
 * Both signals wait until the unlock, as in pw_ntsync.inc.c and pw_wine_threads.c. Two system calls per use, for locks
 * taken some hundred times a second at most. Not recursive; nested ones are released in reverse order.
 * A native thread, which Wine never signals, may use .mutex directly: pthread_cond_wait needs that. */
#ifndef PW_QUIET_MUTEX_H
#define PW_QUIET_MUTEX_H
#include <pthread.h>
#include <signal.h>
#ifdef __ORBIS__
extern int pw_wine_pthread_sigmask(int how,const sigset_t *set,sigset_t *old);  /* SDK signal layout */
#define PW_QUIET_SIGMASK pw_wine_pthread_sigmask
#else
#define PW_QUIET_SIGMASK pthread_sigmask
#endif
struct pw_quiet_mutex {pthread_mutex_t mutex;sigset_t saved;int masked;};  /* saved, masked: the owner's */
#define PW_QUIET_MUTEX_INIT {.mutex=PTHREAD_MUTEX_INITIALIZER}
static inline int pw_quiet_block(sigset_t *previous)
{
    sigset_t set;
    sigemptyset(&set);sigaddset(&set,SIGQUIT);sigaddset(&set,SIGUSR1);
    return !PW_QUIET_SIGMASK(SIG_BLOCK,&set,previous);
}
static inline void pw_quiet_lock(struct pw_quiet_mutex *lock)
{
    sigset_t previous;
    int masked=pw_quiet_block(&previous);
    pthread_mutex_lock(&lock->mutex);
    lock->masked=masked;
    if(masked) lock->saved=previous;
}
static inline void pw_quiet_unlock(struct pw_quiet_mutex *lock)
{
    sigset_t previous;
    int masked=lock->masked;
    if(masked) previous=lock->saved;
    pthread_mutex_unlock(&lock->mutex);
    if(masked) PW_QUIET_SIGMASK(SIG_SETMASK,&previous,NULL);
}
#endif
