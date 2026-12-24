/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Overlapped pipe reads in a separate process (OrbisDesk 07.49, tools/build-wine-delete-server.py queue_apc).
 *
 * The reader copies Playden's Launcher.exe pump loop (the GTA IV Social Club launcher): one manual-reset event,
 * ResetEvent, overlapped ReadFile, WaitForSingleObject(event, INFINITE), then GetOverlappedResult without waiting,
 * on a message-mode pipe made as the launcher makes rgsc_gameinst_0. A writer sends 20,000 numbered 24- and 57-byte
 * messages with varied pacing. Before 07.49 the console's server dropped a read's completion when the reading thread
 * of a separate process was outside a server wait (SIGUSR1 does not reach it): the event was set, the read stayed
 * STATUS_PENDING and its message was gone, and the launcher closed the pipe (Social Club error 17).
 *
 * Rounds, three of each: "thread" (writer thread in this process) and "separate" (this program writes; a 64-bit copy
 * in sep\ beside it reads, run as a separate process on the console because of the dummy libcef.dll there).
 * A round passes when every message arrives in order, no read is found pending after its event, and no
 * GetOverlappedResult fails. Results go to pipe_completion_test.log beside the program, ending in
 * "VERDICT: PASS" or "VERDICT: FAIL"; stdout gets "OK" on a pass (host runner, tools/test-pipe-completion.py).
 *
 * Layout: pipe_completion_test.exe (32-bit, the game's side), sep\pipe_completion_test64.exe (64-bit, the
 * launcher's side), sep\libcef.dll (any file). Arguments: "nobox" skips the closing message box. */
#include <windows.h>
#include <stdio.h>
#include <string.h>

#define MSGS 20000
#define ROUNDS 3
#define STATUS_PENDING_VALUE 0x103

static FILE *logf;
static char logpath[MAX_PATH];
static char pipename[96];

/* progress, for a hang report every 5 s */
static volatile LONG phase, cur_expect, stop_watch, generation;
static volatile OVERLAPPED *cur_ov;
static const char *phases[] = {"start", "connect", "ReadFile", "wait for the event", "GetOverlappedResult", "checking",
                               "done"};

static void out(const char *fmt, ...)
{
    va_list ap;
    if (!logf) return;
    va_start(ap, fmt);
    vfprintf(logf, fmt, ap);
    va_end(ap);
    fflush(logf);
}

static DWORD WINAPI watchdog(void *arg)
{
    LONG last = -1, gen = (LONG)(LONG_PTR)arg;
    while (!stop_watch && gen == generation)
    {
        Sleep(5000);
        if (stop_watch || gen != generation) break;
        if (cur_expect == last)
            out("  no progress: %ld messages so far, in %s, read status %08lx bytes %lu\n", cur_expect, phases[phase],
                cur_ov ? (unsigned long)cur_ov->Internal : 0ul, cur_ov ? (unsigned long)cur_ov->InternalHigh : 0ul);
        last = cur_expect;
    }
    return 0;
}

static unsigned rnd(unsigned *s)
{
    *s = *s * 1103515245u + 12345u;
    return *s >> 8;
}

/* the game's side: numbered messages, synchronous writes */
static int writer(const char *name)
{
    HANDLE h = INVALID_HANDLE_VALUE;
    unsigned s = GetTickCount(), i;
    int tries;
    char msg[64];

    for (tries = 0; tries < 6000 && h == INVALID_HANDLE_VALUE; tries++)
    {
        h = CreateFileA(name, GENERIC_READ | GENERIC_WRITE, 0, NULL, OPEN_EXISTING, 0, NULL);
        if (h == INVALID_HANDLE_VALUE) Sleep(10);
    }
    if (h == INVALID_HANDLE_VALUE) return 2;
    for (i = 0; i < MSGS; i++)
    {
        DWORD len = (rnd(&s) % 8) ? 24 : 57, done, r = rnd(&s) % 16, k;
        memset(msg, 0, sizeof(msg));
        memcpy(msg, &i, 4);
        memcpy(msg + 4, &len, 4);
        if (!WriteFile(h, msg, len, &done, NULL) || done != len)
        {
            CloseHandle(h);
            return 3;
        }
        /* pacing: bursts back to back, short spins, yields and real sleeps */
        if (r < 6) continue;
        if (r < 10) for (k = rnd(&s) % 20000; k; k--) YieldProcessor();
        else if (r < 14) Sleep(0);
        else Sleep(1);
    }
    CloseHandle(h);
    return 0;
}

static DWORD WINAPI writer_thread(void *arg)
{
    (void)arg;
    return writer(pipename);
}

/* the launcher's side; returns TRUE when the round passed */
static BOOL run(const char *mode, BOOL own_writer)
{
    HANDLE pipe, ev = NULL, th = NULL;
    char buf[0x1000];
    unsigned expect = 0, at_once = 0, pending = 0, races = 0, lost = 0, gor_fail = 0, bad = 0, read_fail = 0;
    DWORD start = GetTickCount(), err, n, writer_exit = 0;
    BOOL connected = FALSE, pass;

    InterlockedIncrement(&generation);
    phase = 1; cur_expect = 0; cur_ov = NULL; stop_watch = 0;
    {
        HANDLE wd = CreateThread(NULL, 0, watchdog, (void *)(LONG_PTR)generation, 0, NULL);
        if (wd) CloseHandle(wd);
    }
    /* as Launcher.exe: FILE_FLAG_FIRST_PIPE_INSTANCE | FILE_FLAG_OVERLAPPED | PIPE_ACCESS_DUPLEX,
     * PIPE_TYPE_MESSAGE | PIPE_READMODE_MESSAGE, one instance, 0x1000-byte buffers */
    pipe = CreateNamedPipeA(pipename, 0x40080003, 6, 1, 0x1000, 0x1000, 0, NULL);
    if (pipe == INVALID_HANDLE_VALUE)
    {
        out("%s: CreateNamedPipe failed %lu\n", mode, GetLastError());
        out("RESULT %s FAIL\n", mode);
        stop_watch = 1;
        return FALSE;
    }
    if (own_writer) th = CreateThread(NULL, 0, writer_thread, NULL, 0, NULL);
    {
        OVERLAPPED ov;
        memset(&ov, 0, sizeof(ov));
        ov.hEvent = CreateEventA(NULL, TRUE, FALSE, NULL);
        if (ConnectNamedPipe(pipe, &ov) || GetLastError() == ERROR_PIPE_CONNECTED) connected = TRUE;
        else if (GetLastError() == ERROR_IO_PENDING && !WaitForSingleObject(ov.hEvent, 120000)) connected = TRUE;
        else CancelIo(pipe);
        CloseHandle(ov.hEvent);
    }
    if (!connected) out("%s: the writer never connected\n", mode);
    else ev = CreateEventA(NULL, TRUE, FALSE, NULL);   /* manual reset, not signalled */
    while (connected)
    {
        OVERLAPPED ov;
        memset(&ov, 0, sizeof(ov));
        ov.hEvent = ev;
        cur_ov = &ov; cur_expect = expect;
        ResetEvent(ev);
        n = 0;
        phase = 2;
        if (ReadFile(pipe, buf, sizeof(buf), &n, &ov)) at_once++;
        else
        {
            err = GetLastError();
            if (err != ERROR_IO_PENDING)
            {
                if (err != ERROR_BROKEN_PIPE) read_fail++;
                break;
            }
            pending++;
            phase = 3;
            if (WaitForSingleObject(ev, INFINITE))
            {
                out("%s: wait failed %lu\n", mode, GetLastError());
                read_fail++;
                break;
            }
            phase = 4;
            if (ov.Internal == STATUS_PENDING_VALUE)
            {
                /* the bug: event set, read still pending. Give the result many server calls to arrive (system APCs
                 * run only in server calls on the console), then cancel and go on, so the run ends either way */
                static HANDLE never;
                unsigned spins = 0;
                races++;
                if (!never) never = CreateEventA(NULL, TRUE, FALSE, NULL);
                while (ov.Internal == STATUS_PENDING_VALUE && spins < 4000)
                {
                    WaitForSingleObject(never, 1);
                    spins++;
                }
                if (races <= 10)
                    out("%s: event set while the read of message %u was pending; after %u server calls its status is "
                        "%08lx\n", mode, expect, spins, (unsigned long)ov.Internal);
                if (ov.Internal == STATUS_PENDING_VALUE)
                {
                    DWORD got = 0;
                    CancelIoEx(pipe, &ov);
                    if (GetOverlappedResult(pipe, &ov, &got, TRUE) && got > 15) n = got;
                    else
                    {
                        lost++;
                        continue;
                    }
                }
                else n = (DWORD)ov.InternalHigh;
            }
            else if (!GetOverlappedResult(pipe, &ov, &n, FALSE))
            {
                err = GetLastError();
                if (err == ERROR_BROKEN_PIPE) break;
                gor_fail++;
                if (gor_fail <= 5)
                    out("%s: GetOverlappedResult failed %lu at message %u (Launcher.exe would quit here)\n", mode, err,
                        expect);
                if (!GetOverlappedResult(pipe, &ov, &n, TRUE))
                {
                    read_fail++;
                    break;
                }
            }
        }
        phase = 5;
        if (n <= 15)
        {
            bad++;
            continue;
        }
        {
            unsigned seq, len;
            memcpy(&seq, buf, 4);
            memcpy(&len, buf + 4, 4);
            if (seq != expect || len != n)
            {
                if (bad < 5) out("%s: got message %u (%lu bytes), expected %u\n", mode, seq, n, expect);
                bad++;
                expect = seq;
            }
            expect++;
        }
    }
    if (ev) CloseHandle(ev);
    cur_ov = NULL; phase = 6; stop_watch = 1;
    if (th)
    {
        WaitForSingleObject(th, 20000);
        GetExitCodeThread(th, &writer_exit);
        CloseHandle(th);
    }
    CloseHandle(pipe);
    pass = connected && expect == MSGS && !races && !lost && !gor_fail && !bad && !read_fail && !writer_exit;
    out("%s: %u of %u messages in %lu ms; at once %u, pending %u, event before result %u, lost %u, "
        "GetOverlappedResult failures %u, wrong %u, read failures %u, writer exit %lu\n", mode, expect, MSGS,
        GetTickCount() - start, at_once, pending, races, lost, gor_fail, bad, read_fail, writer_exit);
    out("RESULT %s %s\n", mode, pass ? "PASS" : "FAIL");
    return pass;
}

/* every round wrote one RESULT line; the separate reader's are read back from the log */
static BOOL verdict(int *results)
{
    FILE *f = fopen(logpath, "r");
    char line[512];
    BOOL pass = TRUE;
    *results = 0;
    if (!f) return FALSE;
    while (fgets(line, sizeof(line), f))
    {
        if (strncmp(line, "---- pipe_completion_test", 25) == 0) { *results = 0; pass = TRUE; }
        if (strncmp(line, "RESULT ", 7)) continue;
        (*results)++;
        if (!strstr(line, " PASS")) pass = FALSE;
    }
    fclose(f);
    return pass && *results == 2 * ROUNDS;
}

int main(int argc, char **argv)
{
    char dir[MAX_PATH], reader[MAX_PATH], cmd[MAX_PATH * 3], *slash;
    int round, results;
    BOOL pass;

    if (argc >= 4 && !strcmp(argv[1], "reader"))
    {
        /* the separate 64-bit process: the launcher's side */
        snprintf(pipename, sizeof(pipename), "%s", argv[2]);
        snprintf(logpath, sizeof(logpath), "%s", argv[3]);
        if (!(logf = fopen(logpath, "a"))) return 1;
        out("reader (%d-bit) pid %lu started\n", (int)sizeof(void *) * 8, GetCurrentProcessId());
        pass = run("separate", FALSE);
        fclose(logf);
        return pass ? 0 : 1;
    }
    GetModuleFileNameA(NULL, dir, sizeof(dir));
    if ((slash = strrchr(dir, '\\'))) slash[1] = 0;
    snprintf(logpath, sizeof(logpath), "%spipe_completion_test.log", dir);
    snprintf(reader, sizeof(reader), "%ssep\\pipe_completion_test64.exe", dir);
    if (!(logf = fopen(logpath, "a"))) return 1;
    out("---- pipe_completion_test (%d-bit) pid %lu ----\n", (int)sizeof(void *) * 8, GetCurrentProcessId());
    for (round = 0; round < ROUNDS; round++)
    {
        PROCESS_INFORMATION pi;
        STARTUPINFOA si;
        DWORD code, w;

        snprintf(pipename, sizeof(pipename), "\\\\.\\pipe\\pw_pipe_completion_%lu_thread_%d", GetCurrentProcessId(),
                 round);
        run("thread", TRUE);

        /* this program writes, as the 32-bit game does; a separate 64-bit reader reads, as the launcher does */
        snprintf(pipename, sizeof(pipename), "\\\\.\\pipe\\pw_pipe_completion_%lu_separate_%d",
                 GetCurrentProcessId(), round);
        snprintf(cmd, sizeof(cmd), "\"%s\" reader %s \"%s\"", reader, pipename, logpath);
        memset(&si, 0, sizeof(si));
        si.cb = sizeof(si);
        fclose(logf);
        logf = NULL;
        if (!CreateProcessA(NULL, cmd, NULL, NULL, FALSE, 0, NULL, NULL, &si, &pi))
        {
            logf = fopen(logpath, "a");
            out("separate: the reader did not start, error %lu (%s)\nRESULT separate FAIL\n", GetLastError(), cmd);
            continue;
        }
        code = writer(pipename);
        w = WaitForSingleObject(pi.hProcess, 120000);
        logf = fopen(logpath, "a");
        if (code || w) out("separate round %d: writer exit %lu, reader wait %lu\n", round, code, w);
        CloseHandle(pi.hProcess);
        CloseHandle(pi.hThread);
    }
    fclose(logf);
    pass = verdict(&results);
    logf = fopen(logpath, "a");
    out("VERDICT: %s (%d of %d rounds reported)\n", pass ? "PASS" : "FAIL", results, 2 * ROUNDS);
    fclose(logf);
    if (pass) printf("OK\n");
    else printf("FAIL: see %s\n", logpath);
    if (argc < 2 || strcmp(argv[1], "nobox"))
        MessageBoxA(NULL, pass ? "Pipe completion test PASSED." : "Pipe completion test FAILED. See pipe_completion_test.log.",
                    "pipe_completion_test", MB_OK | (pass ? MB_ICONINFORMATION : MB_ICONERROR));
    return pass ? 0 : 1;
}
