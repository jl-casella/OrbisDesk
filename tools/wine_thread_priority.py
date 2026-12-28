# SPDX-License-Identifier: LGPL-2.1-or-later
"""server/thread.c hands each thread's Windows priority to platform/ps4/pw_wine_threads.c (thread_prio, off by default).

Without setpriority() for one thread, Wine's own apply_thread_priority is empty on the console.
"""
OLD = '''static void apply_thread_priority( struct thread *thread )
{
}
'''
NEW = '''static void apply_thread_priority( struct thread *thread )
{
#ifdef __ORBIS__
    extern void pw_wine_thread_priority( int pid, long tid, int base );

    /* not the effective priority: the process class in it is every program's (pw_thread_priority.h) */
    if (thread->unix_tid != -1) pw_wine_thread_priority( thread->unix_pid, thread->unix_tid, thread->base_priority );
#endif
}
'''


def server_thread(text):
    if text.count(OLD) != 1:
        raise ValueError('server/thread.c: apply_thread_priority is not as expected')
    return text.replace(OLD, NEW)
