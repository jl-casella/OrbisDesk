/* platform/ps4/pw_quiet_mutex.h: a thread that is ended by a signal while it holds the lock ends after the unlock, also with
 * a second lock inside, and the lock stays usable. argv[1]: with a plain mutex instead, the lock is lost (the 07.98 freeze). */
#include "../platform/ps4/pw_quiet_mutex.h"
#include <assert.h>
#include <errno.h>
#include <stdio.h>
#include <time.h>
#include <unistd.h>
static struct pw_quiet_mutex outer=PW_QUIET_MUTEX_INIT,inner=PW_QUIET_MUTEX_INIT;
static int plain,holding,finished,past;
static void quit(int signal) {(void)signal;pthread_exit(NULL);}
static void *game(void *unused)
{
    (void)unused;
    if(plain) pthread_mutex_lock(&outer.mutex);
    else {pw_quiet_lock(&outer);pw_quiet_lock(&inner);}
    __atomic_store_n(&holding,1,__ATOMIC_RELEASE);
    for(int i=0;i<20;i++) usleep(5000);          /* the signal comes here */
    if(plain) pthread_mutex_unlock(&outer.mutex);
    else {
        pw_quiet_unlock(&inner);
        __atomic_store_n(&finished,1,__ATOMIC_RELEASE);   /* the inner unlock must not deliver it */
        pw_quiet_unlock(&outer);
    }
    __atomic_store_n(&past,1,__ATOMIC_RELEASE);
    return NULL;
}
int main(int argc,char **argv)
{
    struct sigaction action={.sa_handler=quit};
    (void)argv;plain=argc>1;
    sigaction(SIGQUIT,&action,NULL);
    for(int round=0;round<(plain?1:10);round++) {
        pthread_t thread;struct timespec limit;
        holding=finished=past=0;
        assert(!pthread_create(&thread,NULL,game,NULL));
        while(!__atomic_load_n(&holding,__ATOMIC_ACQUIRE)) usleep(100);
        assert(!pthread_kill(thread,SIGQUIT));
        pthread_join(thread,NULL);
        clock_gettime(CLOCK_REALTIME,&limit);limit.tv_sec++;
        int rc=pthread_mutex_timedlock(&outer.mutex,&limit);
        if(plain) {assert(rc==ETIMEDOUT);puts("plain mutex: lost with its owner, as on the console");return 0;}
        assert(!rc && finished && !past);          /* ended, but only once both locks were free */
        pthread_mutex_unlock(&outer.mutex);
        assert(!pthread_mutex_trylock(&inner.mutex));pthread_mutex_unlock(&inner.mutex);
    }
    sigset_t now;pw_quiet_lock(&outer);pw_quiet_unlock(&outer);
    pthread_sigmask(SIG_BLOCK,NULL,&now);assert(!sigismember(&now,SIGQUIT) && !sigismember(&now,SIGUSR1));
    puts("PASS: ended after the unlock, both locks usable, the signal mask as before");
    return 0;
}
