/* SPDX-License-Identifier: LGPL-2.1-or-later */
/* The eboot of a PS4 Home-screen tile (docs/HOME_TILES.md, tools/build-home-forwarder.py). Every tile's package
 * carries this same program; only its title ID differs. Started from Home, it:
 *   1. reads its own title ID from /app0/home-link-tile.txt, which the builder writes into each package;
 *   2. writes a request naming it to /data/orbisdesk/home-links/request (a .tmp file, then a rename; native/home_link.h);
 *   3. launches OrbisDesk (HL_ORBISDESK_TITLE) by title ID with sceLncUtilLaunchApp, loaded from libSceSystemService.
 * It never names a game: OrbisDesk resolves the tile's game from its own record. On a refused launch, the request is
 * removed, so a later ordinary start of OrbisDesk does not run it. Each step goes to
 * /data/orbisdesk/home-links/forwarder.log with its result and errno, as the probes log (native/disc_probe.c).
 * If the sandbox cannot write the request, it tries again after GoldHEN's SDK jailbreak, and undoes it. */
#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>
#include <orbis/libkernel.h>

#include "home_link.h"

#define HL_FORWARDER_LOG HL_DIR "/forwarder.log"
#define HL_FORWARDER_VERSION "6"
#define HL_FORWARDER_TILE_FILE "/app0/home-link-tile.txt"

static int log_fd = -1;
static void note( const char *format, ... )
{
    char line[512];
    va_list ap;
    int n;
    va_start( ap, format );
    n = vsnprintf( line, sizeof(line) - 1, format, ap );
    va_end( ap );
    if (n < 0) return;
    if (n > (int)sizeof(line) - 2) n = sizeof(line) - 2;
    line[n++] = '\n';
    line[n] = 0;
    sceKernelDebugOutText( 0, line );
    if (log_fd >= 0) { write( log_fd, line, (size_t)n ); fsync( log_fd ); }
}

/* GoldHEN Plugins SDK (MIT, github.com/GoldHEN/GoldHEN_Plugins_SDK), as in native/disc_probe.c */
struct jailbreak_backup
{
    uint32_t cr_uid, cr_ruid, cr_rgid, cr_groups;
    uint64_t cr_paid, cr_caps[2];
    void *cr_prison, *fd_cdir, *fd_jdir, *fd_rdir;
};
static long sdk_cmd( uint64_t cmd, void *data, int *error )
{
    long ret;
    unsigned char failed;
    __asm__ volatile( "syscall\n\tsetc %1"
                      : "=a"(ret), "=q"(failed)
                      : "a"(0L), "D"(500L), "S"(cmd), "d"(data)
                      : "rcx", "r8", "r9", "r10", "r11", "memory", "cc" );
    *error = failed ? (int)ret : 0;
    return failed ? -1 : ret;
}

/* OpenOrbis _types/sys_service.h: LncAppParam, and LaunchApp_SkipSystemUpdate in its last field */
struct lnc_app_param
{
    uint32_t size;
    uint32_t user_id;
    uint32_t app_opt;
    uint64_t crash_report;
    uint32_t check_flag;
};

/* the tile's title ID: from HL_FORWARDER_TILE_FILE, which tools/build-home-forwarder.py writes into each package.
 * The package's param.sfo is not under /app0 on the console (the system keeps it outside the app's file system,
 * errno 2 on 12.50), so it is only a fallback. */
static int read_title_id( char out[10] )
{
    char text[32];
    unsigned char sfo[16384];
    ssize_t got;
    int fd = open( HL_FORWARDER_TILE_FILE, O_RDONLY );
    if (fd >= 0)
    {
        got = read( fd, text, sizeof(text) - 1 );
        close( fd );
        if (got > 0)
        {
            text[got] = 0;
            text[strcspn( text, "\r\n" )] = 0;
            if (hl_tile_id_valid( text )) { memcpy( out, text, 10 ); return 1; }
        }
        note( "PWHOMELINK forwarder tile_file read=%zd invalid", got );
    }
    else note( "PWHOMELINK forwarder tile_file open errno=%d", errno );
    fd = open( "/app0/sce_sys/param.sfo", O_RDONLY );
    if (fd < 0) { note( "PWHOMELINK forwarder sfo open errno=%d", errno ); return 0; }
    got = read( fd, sfo, sizeof(sfo) );
    close( fd );
    if (got <= 0) { note( "PWHOMELINK forwarder sfo read=%zd errno=%d", got, errno ); return 0; }
    if (!hl_sfo_title_id( sfo, (size_t)got, out )) { note( "PWHOMELINK forwarder sfo no_tile_id bytes=%zd", got ); return 0; }
    return 1;
}

static void make_request_id( char out[17] )
{
    unsigned lo, hi;
    uint64_t mix;
    __asm__ volatile( "rdtsc" : "=a"(lo), "=d"(hi) );
    mix = ((uint64_t)hi << 32 | lo) ^ (sceKernelGetProcessTime() << 20) ^ (uint64_t)getpid() * 0x9e3779b97f4a7c15ull;
    snprintf( out, 17, "%016llx", (unsigned long long)mix );
}

/* the request, as HL_REQUEST.tmp then renamed; 0 or errno */
static int write_request( const char *text )
{
    char tmp[sizeof(HL_REQUEST) + 8];
    size_t length = strlen( text );
    int fd, error = 0;
    snprintf( tmp, sizeof(tmp), "%s.tmp", HL_REQUEST );
    mkdir( "/data/orbisdesk", 0777 );
    mkdir( HL_DIR, 0777 );
    fd = open( tmp, O_WRONLY | O_CREAT | O_TRUNC, 0666 );
    if (fd < 0) return errno;
    fchmod( fd, 0666 );     /* OrbisDesk claims it by rename and reads it, whatever user it runs as */
    if (write( fd, text, length ) != (ssize_t)length) error = errno ? errno : EIO;
    fsync( fd );
    close( fd );
    if (!error && rename( tmp, HL_REQUEST )) error = errno;
    if (error) unlink( tmp );
    return error;
}

/* a system library, from the sandbox's random word as native/pwbase_probe.c and native/hw_pad.c load them: an app's
 * /system/common/lib does not exist (0x80020002 on 12.50, W030) */
const char *sceKernelGetFsSandboxRandomWord( void );
static int load_system_module( const char *name )
{
    const char *word = sceKernelGetFsSandboxRandomWord();
    const char *dirs[3] = { "common/lib", "priv/lib", NULL };
    char path[128];
    int module = -1;
    for (int i = 0; i < 3 && module < 0; i++)
    {
        if (dirs[i]) snprintf( path, sizeof(path), "/%s/%s/%s", word ? word : "system", dirs[i], name );
        else snprintf( path, sizeof(path), "/system/common/lib/%s", name );
        module = sceKernelLoadStartModule( path, 0, NULL, 0, NULL, NULL );
    }
    note( "PWHOMELINK forwarder module name=%s rc=%#x path=%s", name, (unsigned)module, path );
    return module;
}

int main( void )
{
    struct hl_request request;
    struct lnc_app_param param;
    char text[256];
    int (*user_init)( void * ) = NULL, (*foreground)( int32_t * ) = NULL;
    int (*launch)( const char *, const char **, struct lnc_app_param * ) = NULL;
    int (*load_exec)( const char *, char *const * ) = NULL;
    int32_t user = -1;
    int written, system_module, user_module, rc;

    mkdir( "/data/orbisdesk", 0777 );
    mkdir( HL_DIR, 0777 );
    log_fd = open( HL_FORWARDER_LOG, O_WRONLY | O_CREAT | O_APPEND, 0666 );
    note( "PWHOMELINK forwarder version=" HL_FORWARDER_VERSION " start log_fd=%d pid=%d uid=%d time=%lld", log_fd,
          getpid(), getuid(), (long long)time( NULL ) );

    system_module = load_system_module( "libSceSystemService.sprx" );
    user_module = load_system_module( "libSceUserService.sprx" );
    if (system_module >= 0)
    {
        /* an app's lookup of sceLncUtilLaunchApp finds nothing on 12.50 (forwarder 3); the public
         * sceSystemServiceLaunchApp takes the same arguments (upstream/playden-ps5 title_runtime.cpp) */
        int lnc = sceKernelDlsym( system_module, "sceLncUtilLaunchApp", (void **)&launch ), pub = 0;
        if (!launch) pub = sceKernelDlsym( system_module, "sceSystemServiceLaunchApp", (void **)&launch );
        note( "PWHOMELINK forwarder launch_lookup lnc=%#x public=%#x via=%s", (unsigned)lnc, (unsigned)pub,
              !launch ? "none" : lnc ? "public" : "lnc" );
        sceKernelDlsym( system_module, "sceSystemServiceLoadExec", (void **)&load_exec );
    }
    if (user_module >= 0)
    {
        sceKernelDlsym( user_module, "sceUserServiceInitialize", (void **)&user_init );
        sceKernelDlsym( user_module, "sceUserServiceGetForegroundUser", (void **)&foreground );
    }
    note( "PWHOMELINK forwarder modules system=%#x user=%#x launch=%d load_exec=%d user_init=%d foreground=%d",
          (unsigned)system_module, (unsigned)user_module, launch != NULL, load_exec != NULL, user_init != NULL,
          foreground != NULL );
    memset( &request, 0, sizeof(request) );
    request.version = HL_REQUEST_VERSION;
    if (!read_title_id( request.tile )) goto end;
    make_request_id( request.id );
    request.time = (long long)time( NULL );
    if (!hl_request_format( &request, text, sizeof(text) )) goto end;

    written = write_request( text );
    note( "PWHOMELINK forwarder request tile=%s request=%s write=%d where=sandbox", request.tile, request.id, written );
    if (written)
    {
        struct jailbreak_backup backup;
        struct sigaction ignore;
        int error = 0;
        long jb;
        memset( &ignore, 0, sizeof(ignore) );
        ignore.sa_handler = SIG_IGN;
        sigaction( SIGSYS, &ignore, NULL );     /* without GoldHEN, syscall 500 raises SIGSYS */
        memset( &backup, 0, sizeof(backup) );
        jb = sdk_cmd( 2, &backup, &error );
        note( "PWHOMELINK forwarder jailbreak rc=%ld errno=%d uid=%d", jb, error, getuid() );
        if (!jb && !error)
        {
            written = write_request( text );
            jb = sdk_cmd( 3, &backup, &error );
            note( "PWHOMELINK forwarder request write=%d where=jailbroken unjailbreak rc=%ld errno=%d", written, jb, error );
        }
        if (written) goto end;
    }

    if (user_init) user_init( NULL );
    rc = foreground ? foreground( &user ) : -1;
    note( "PWHOMELINK forwarder foreground_user rc=%#x user=%#x", (unsigned)rc, (unsigned)user );
    if (!launch)
    {
        unlink( HL_REQUEST );
        note( "PWHOMELINK forwarder no_launch request_removed" );
        goto end;
    }

    /* the launch service takes it only from a system process (0x8094000f, "isSystemProcess(session) value is
     * false" for an app, forwarder 4): GoldHEN's jailbreak gives this process system credentials, as Itemzflow
     * launches titles. It stays jailbroken: the process ends right after. */
    {
        struct jailbreak_backup backup;
        struct sigaction ignore;
        int error = 0;
        long jb;
        memset( &ignore, 0, sizeof(ignore) );
        ignore.sa_handler = SIG_IGN;
        sigaction( SIGSYS, &ignore, NULL );     /* without GoldHEN, syscall 500 raises SIGSYS */
        memset( &backup, 0, sizeof(backup) );
        jb = sdk_cmd( 2, &backup, &error );
        note( "PWHOMELINK forwarder launch_jailbreak rc=%ld errno=%d uid=%d", jb, error, getuid() );
    }
    memset( &param, 0, sizeof(param) );
    param.size = sizeof(param);
    param.user_id = (uint32_t)user;
    param.check_flag = 2;   /* LaunchApp_SkipSystemUpdate */
    rc = launch( HL_ORBISDESK_TITLE, NULL, &param );
    note( "PWHOMELINK forwarder launch title=" HL_ORBISDESK_TITLE " request=%s rc=%#x", request.id, (unsigned)rc );
    if (rc == (int)0x80940010)
    {
        /* another big app is running, this forwarder itself: the system closes it and then starts OrbisDesk
         * (forwarder 5: checkExistingApp 0x80940010, then launchApp(ORBW00002) once this title had gone).
         * The request stays for OrbisDesk; this title leaves now. */
        note( "PWHOMELINK forwarder launch_after_close request=%s", request.id );
        goto end;
    }
    if (rc)
    {
        /* refused (OrbisDesk not installed, already running...): a later ordinary start must not run it */
        int removed = unlink( HL_REQUEST );
        note( "PWHOMELINK forwarder launch_refused request_removed=%d errno=%d", removed, removed ? errno : 0 );
        goto end;
    }
    /* the system closes this title to start OrbisDesk; if it is still here, say so and close it */
    for (int i = 0; i < 20; i++) sceKernelUsleep( 500000 );
    note( "PWHOMELINK forwarder still_running_after_launch s=10" );

end:
    note( "PWHOMELINK forwarder end" );
    if (log_fd >= 0) close( log_fd );
    /* an app must not return from main: the system takes that for a crash (SIGSYS, CE-34878-0) */
    if (load_exec) load_exec( "exit", NULL );
    for (;;) sceKernelUsleep( 1000000 );
}
