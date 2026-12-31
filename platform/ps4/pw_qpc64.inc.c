/* SPDX-License-Identifier: LGPL-2.1-or-later */

/* RtlQueryPerformanceCounter of 64-bit programs from the CPU's time stamp counter, without a system call
 * (tools/build-guest-hw.py puts it in dlls/ntdll/time.c). Off unless the launcher passes PW_FAST_QPC_HZ, the platform's
 * TSC frequency; it does by default (fast_qpc, native/hw_perf_experiments.h).
 *
 * Wine's clock stays the reference: about four times a second one caller compares both. A TSC that differs from it
 * by more than 0.1 ms, or runs backwards, is not used until it agrees again. Readers take no lock: a guest thread can
 * be ended anywhere, and one ended while it calibrates only leaves every caller on Wine's clock. No value is ever
 * smaller than one returned before, on any core. */
#ifndef PW_QPC64_SETTING  /* pw_wow64_qpc.inc.c, the clock of 32-bit programs, has its own */
#define PW_QPC64_SETTING L"PW_FAST_QPC_HZ"
#endif

static ULONGLONG pw_qpc64_hz;
static LONG pw_qpc64_state;                          /* 0: not configured, 1: off, 2: on */
static LONG pw_qpc64_seq;                            /* odd while a caller writes the calibration below */
static ULONGLONG pw_qpc64_tsc, pw_qpc64_clock;
static LONG pw_qpc64_good;
static LONGLONG pw_qpc64_last;

#ifndef PW_QPC64_TSC
static inline ULONGLONG pw_qpc64_read_tsc(void)
{
    unsigned int lo, hi;
    __asm__ volatile( "lfence; rdtsc; lfence" : "=a" (lo), "=d" (hi) :: "memory" );
    return ((ULONGLONG)hi << 32) | lo;
}
#define PW_QPC64_TSC() pw_qpc64_read_tsc()
#endif

static BOOL pw_qpc64_configure(void)
{
    UNICODE_STRING name, value;
    WCHAR buffer[16];
    ULONGLONG hz = 0;
    unsigned int i;

    if (!NtCurrentTeb()->Peb->ProcessParameters) return FALSE;  /* too early, ask again */
    RtlInitUnicodeString( &name, PW_QPC64_SETTING );
    value.Buffer = buffer;
    value.Length = 0;
    value.MaximumLength = sizeof(buffer);
    if (!RtlQueryEnvironmentVariable_U( NULL, &name, &value ) && value.Length <= 10 * sizeof(WCHAR))
    {
        for (i = 0; i < value.Length / sizeof(WCHAR); i++)
        {
            if (buffer[i] < '0' || buffer[i] > '9') break;
            hz = hz * 10 + buffer[i] - '0';
        }
        if (i < value.Length / sizeof(WCHAR)) hz = 0;
    }
    if (hz < 1000000 || hz > 10000000000ull) hz = 0;
    __atomic_store_n( &pw_qpc64_hz, hz, __ATOMIC_RELAXED );
    __atomic_store_n( &pw_qpc64_state, hz ? 2 : 1, __ATOMIC_RELEASE );
    return hz != 0;
}

static LONGLONG pw_qpc64_forward( LONGLONG now )
{
    LONGLONG last = __atomic_load_n( &pw_qpc64_last, __ATOMIC_ACQUIRE );
    while (now > last)
        if (__atomic_compare_exchange_n( &pw_qpc64_last, &last, now, FALSE, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE )) return now;
    return last;
}

/* Wine's clock, and the calibration when it is due and no other thread is at it */
static LONGLONG pw_qpc64_slow( ULONGLONG hz )
{
    LONG seq = __atomic_load_n( &pw_qpc64_seq, __ATOMIC_ACQUIRE );
    ULONGLONG before, after, middle;
    LARGE_INTEGER now;

    if ((seq & 1) || !__atomic_compare_exchange_n( &pw_qpc64_seq, &seq, seq + 1, FALSE, __ATOMIC_SEQ_CST, __ATOMIC_RELAXED ))
    {
        NtQueryPerformanceCounter( &now, NULL );
        return now.QuadPart;
    }
    before = PW_QPC64_TSC();
    NtQueryPerformanceCounter( &now, NULL );
    after = PW_QPC64_TSC();
    middle = before + (after - before) / 2;
    if (after >= before && after - before < hz / 10000)  /* else interrupted: the next caller tries again */
    {
        const ULONGLONG tsc = __atomic_load_n( &pw_qpc64_tsc, __ATOMIC_RELAXED ), elapsed = middle - tsc;

        if (!tsc || middle < tsc || elapsed >= hz / 10)
        {
            LONG good = FALSE;
            if (tsc && middle >= tsc && elapsed <= hz * 4)
            {
                const LONGLONG error = pw_qpc64_clock + elapsed * 10000000ull / hz - now.QuadPart;
                good = error >= -1000 && error <= 1000;
            }
            __atomic_store_n( &pw_qpc64_tsc, middle, __ATOMIC_RELAXED );
            __atomic_store_n( &pw_qpc64_clock, now.QuadPart, __ATOMIC_RELAXED );
            __atomic_store_n( &pw_qpc64_good, good, __ATOMIC_RELAXED );
        }
    }
    __atomic_store_n( &pw_qpc64_seq, seq + 2, __ATOMIC_RELEASE );
    return now.QuadPart;
}

static BOOL pw_qpc64( LARGE_INTEGER *counter )
{
    const LONG state = __atomic_load_n( &pw_qpc64_state, __ATOMIC_ACQUIRE );
    ULONGLONG hz, tsc, clock, elapsed;
    LONG seq, good;

    if (state != 2 && (state || !pw_qpc64_configure())) return FALSE;
    hz = __atomic_load_n( &pw_qpc64_hz, __ATOMIC_RELAXED );
    seq = __atomic_load_n( &pw_qpc64_seq, __ATOMIC_ACQUIRE );
    tsc = __atomic_load_n( &pw_qpc64_tsc, __ATOMIC_RELAXED );
    clock = __atomic_load_n( &pw_qpc64_clock, __ATOMIC_RELAXED );
    good = __atomic_load_n( &pw_qpc64_good, __ATOMIC_RELAXED );
    __atomic_thread_fence( __ATOMIC_ACQUIRE );
    if (!(seq & 1) && good && __atomic_load_n( &pw_qpc64_seq, __ATOMIC_RELAXED ) == seq)
    {
        elapsed = PW_QPC64_TSC() - tsc;  /* a TSC behind the calibration gives a huge value */
        if (elapsed <= hz / 4)
        {
            counter->QuadPart = pw_qpc64_forward( clock + elapsed * 10000000ull / hz );
            return TRUE;
        }
    }
    counter->QuadPart = pw_qpc64_forward( pw_qpc64_slow( hz ) );
    return TRUE;
}
