# SPDX-License-Identifier: LGPL-2.1-or-later
"""RtlWaitOnAddress: a waiter may not return while a waker still uses its queue entry (dlls/ntdll/sync.c).

The entry lives on the waiter's stack. RtlWakeAddressSingle and RtlWakeAddressAll clear entry->addr and only then unlink
the entry; a waiter whose wait ends at that moment (a timeout, or an alert left from before) reads the NULL without the
lock, returns, and its stack is reused while the waker still follows the entry's links. So the wakers read the thread
id, unlink, and clear entry->addr last, with release order; the waiter reads it with acquire order.

tools/build-guest-hw.py applies it to every ntdll.dll of the package: PE64, the i386 guests' and the 32-bit processes'.
"""

WHY = 'A waker clears the wait entry last, so its waiter cannot return under it (RtlWaitOnAddress).'

PAIRS = (
    ('''    if (entry.addr)
    {
        spin_lock( &queue->lock );''',
     '''    /* PS4 hardware build: NULL is the waker's last access to the entry (tools/wine_wait_address.py) */
    if (ReadPointerAcquire( (void * const volatile *)&entry.addr ))
    {
        spin_lock( &queue->lock );'''),
    ('''            entry->addr = NULL;
            list_remove( &entry->entry );
            if (count == ARRAY_SIZE(tids))
            {
                NtAlertMultipleThreadByThreadId( tids, count, NULL, NULL );
                count = 0;
            }
            tids[count++] = (HANDLE)(ULONG_PTR)entry->tid;
''',
     '''            if (count == ARRAY_SIZE(tids))
            {
                NtAlertMultipleThreadByThreadId( tids, count, NULL, NULL );
                count = 0;
            }
            tids[count++] = (HANDLE)(ULONG_PTR)entry->tid;
            list_remove( &entry->entry );
            /* PS4 hardware build: last, the waiter may return and reuse the entry's stack from here on */
            WritePointerRelease( (void * volatile *)&entry->addr, NULL );
'''),
    ('''            entry->addr = NULL;
            list_remove( &entry->entry );
            break;
''',
     '''            list_remove( &entry->entry );
            /* PS4 hardware build: last, the waiter may return and reuse the entry's stack from here on */
            WritePointerRelease( (void * volatile *)&entry->addr, NULL );
            break;
'''),
)


def patch_sync(text):
    for old, new in PAIRS:
        if text.count(old) != 1:
            raise SystemExit('Unexpected context in dlls/ntdll/sync.c (RtlWaitOnAddress): ' + old[:60])
        text = text.replace(old, new)
    return text
