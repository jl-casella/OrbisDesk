/* A thread that ends with a lock held gives it back; it never releases another thread's lock. */
#define _GNU_SOURCE
#include <assert.h>
#include <errno.h>
#include <pthread.h>
#include <stdio.h>
#include "../platform/ps4/pw_dead_thread_locks.h"
static pthread_mutex_t mutex;
static int depth, release;
static unsigned int given;
static void *ending( void *arg )
{
    int i;
    for (i = 0; i < depth; i++) assert( !pthread_mutex_lock( &mutex ) );
    if (release) given = pw_unlock_own( &mutex );
    pthread_exit( arg );
}
static unsigned int run( int levels, int fix )
{
    pthread_t thread;
    depth = levels; release = fix; given = 0;
    assert( !pthread_create( &thread, NULL, ending, NULL ) && !pthread_join( thread, NULL ) );
    return given;
}
static void init( int type )
{
    pthread_mutexattr_t attr;
    pthread_mutexattr_init( &attr );
    pthread_mutexattr_settype( &attr, type );
    assert( !pthread_mutex_init( &mutex, &attr ) );
}
int main(void)
{
    init( PTHREAD_MUTEX_RECURSIVE );
    assert( run( 1, 1 ) == 1 && run( 3, 1 ) == 3 && run( 0, 1 ) == 0 );
    assert( !pthread_mutex_trylock( &mutex ) );        /* free for the next program */
    assert( run( 0, 1 ) == 0 );                        /* a live owner keeps its lock */
    assert( !pthread_mutex_unlock( &mutex ) && pthread_mutex_unlock( &mutex ) == EPERM );
    init( PTHREAD_MUTEX_ERRORCHECK );
    assert( run( 1, 1 ) == 1 && !pthread_mutex_trylock( &mutex ) && run( 0, 1 ) == 0 );
    assert( !pthread_mutex_unlock( &mutex ) );
    run( 1, 0 );                                       /* the failure without the fix */
    assert( pthread_mutex_trylock( &mutex ) == EBUSY );
    puts( "dead thread locks: ok" );
    return 0;
}
