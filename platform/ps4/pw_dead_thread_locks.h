/* 07.97 (07.96 run-0033): a thread the server has already ended learns it from a server call: the request pipe is
 * closed and abort_thread ends it on the spot. Some of those calls are made with one of ntdll's own locks held
 * (mapping a view, a locked server call, looking up a file descriptor). Under Wine the whole process is going away
 * then; here a closed game's threads end inside a process that stays, and the lock was left with a dead owner:
 * every later program waited for it for ever. The ending thread gives its locks back first. The kernel library and
 * glibc refuse the unlock (EPERM) when the caller is not the owner, so another thread's lock is never touched.
 * Returns the levels given back. Only for recursive and error-checking mutexes, as both of ours are. */
static unsigned int pw_unlock_own( pthread_mutex_t *mutex )
{
    unsigned int levels = 0;
    while (levels < 64 && !pthread_mutex_unlock( mutex )) levels++;
    return levels;
}
