/* SPDX-License-Identifier: LGPL-2.1-or-later */

/* The clock, yields and zero sleeps of 32-bit programs without a call into Wine's Unix side (dlls/wow64/sync.c, through
 * tools/build-wow64native-ps4.py). On by default: native/wine_hardware.c passes PW_WOW64_FAST_QPC_HZ, the platform's TSC
 * frequency; 0 or no value keeps Wine's paths.
 *
 * The clock is the 64-bit ntdll.dll's own. It takes no lock: a thread that was ended while it held one would leave every
 * other 32-bit program of the title waiting for it. */
#define PW_QPC64_SETTING L"PW_WOW64_FAST_QPC_HZ"
#include "pw_qpc64.inc.c"

static BOOL pw_wow64_fast_crossings(void)
{
    const LONG state = __atomic_load_n( &pw_qpc64_state, __ATOMIC_ACQUIRE );
    return state == 2 || (!state && pw_qpc64_configure());
}

static BOOL pw_wow64_qpc( LARGE_INTEGER *counter, LARGE_INTEGER *frequency )
{
    LARGE_INTEGER now;

    if (!counter || !pw_qpc64( &now )) return FALSE;
    counter->QuadPart = now.QuadPart;
    if (frequency) frequency->QuadPart = 10000000;  /* Wine's, the unit of the value above */
    return TRUE;
}

/* The PS4's native syscall ABI returns an error in CF. Reload SS after SYSRET:
 * on Jaguar its hidden attributes may be stale before entering compat mode.
 * This is the same ABI as the native WoW64 provider's FS syscalls.
 * The kernel does not keep r8, r9 and r10 either. Without them in the list a yield stored its status through a lost
 * pointer (07.97-07.99, one fault in most GTA IV sessions; 07.99 run-0061: Prince of Persia took the title down). */
static BOOL pw_wow64_host_call( ULONG_PTR number, ULONG_PTR arg0, void *arg1 )
{
    unsigned char failed;
    __asm__ volatile("syscall; mov %%ss, %%dx; mov %%dx, %%ss; setc %0"
                     : "=q"(failed), "+a"(number) : "D"(arg0), "S"(arg1)
                     : "rcx", "rdx", "r8", "r9", "r10", "r11", "memory", "cc");
    return !failed;
}

static BOOL pw_wow64_yield( NTSTATUS *status )
{
    /* Mirror Wine's GetThreadRusage check, including STATUS_NO_YIELD_PERFORMED.
     * The SDK layout is verified by the native launcher at compile time. */
    struct { LONGLONG fields[16], voluntary, involuntary, reserved[16]; } before, after;
    BOOL measured_before;

    if (!pw_wow64_fast_crossings()) return FALSE;
    measured_before = pw_wow64_host_call( 117 /* getrusage */, 1 /* RUSAGE_THREAD */, &before );
    if (!pw_wow64_host_call( 331 /* sched_yield */, 0, NULL )) return FALSE;
    *status = STATUS_SUCCESS;
    if (measured_before && pw_wow64_host_call( 117, 1, &after ) &&
            before.voluntary == after.voluntary && before.involuntary == after.involuntary)
        *status = STATUS_NO_YIELD_PERFORMED;
    return TRUE;
}
