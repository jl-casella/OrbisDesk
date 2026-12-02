/* SPDX-License-Identifier: LGPL-2.1-or-later */
/* PS4 Home-screen tiles, OrbisDesk's side (docs/HOME_TILES.md): creates and removes the tile of a game. Called by
 * Big Picture's game page (native/steam/steam_bigpicture.inc.cpp), through the weak pw_home_link_* declarations.
 *
 * The forwarder's files are built once on the PC (tools/build-home-forwarder.py) and ship inside OrbisDesk.pkg at
 * /app0/home-links/forwarder/. Creating a tile, the manager:
 *   1. picks the lowest free title ID from HL_GENERATED_FIRST on, with no record and no installed title;
 *   2. makes the tile's package in HL_STAGING (the PS4's package folder, the only one the installer takes): the
 *      forwarder's files with the game's name as its title and the game's picture as its icon (native/home_link_pkg.c);
 *   3. writes the tile's record: HL_TILES/<tile>.txt, the game and what its desktop shortcut starts;
 *   4. has BGFT install the package, and waits for the installer and then for AppInstUtil to report the title.
 * The Home screen shows the name and picture from the package itself. Up to 05.31 tiles were ready-made packages
 * ORBL00001-4 with a generic name, renamed afterwards in the system's database; those still open (the claim reads
 * the same record) and can be removed, but none are made any more.
 * Removing a tile uninstalls the title only when OrbisDesk's own record names it for that game, and the ID is a tile
 * ID. The game, its saves, the prefix and the Windows shortcuts are not touched.
 *
 * The services are loaded on first use and their functions resolved with sceKernelDlsym, so a console where they are
 * missing only loses tiles, not the title's start. Every step goes to the run log as a PWHOMELINK line. */
#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>
#include <orbis/libkernel.h>
#include <orbis/Sysmodule.h>

#include "home_link.h"
#include "home_link_pkg.h"

/* Where the forwarder's files are. /app0 only inside the sandbox: every start is ROOT (04.10), and GoldHEN's escape
 * from the sandbox takes /app0 away before Big Picture runs (native/pop_separate.h; W303's /app0/runtime, errno 2).
 * 05.20 run-0012: no action on the game page, with the files in place at the sandbox mount. From the real root the
 * same files are at the package's sandbox mounts; the first folder that has forwarder/eboot.bin is used. */
static const char *const hl_package_dirs[] = {
    "/app0/home-links",
    "/mnt/sandbox/pfsmnt/" HL_ORBISDESK_TITLE "-app0/home-links",   /* what GoldHEN's FTP lists */
    "/mnt/sandbox/" HL_ORBISDESK_TITLE "_000/app0/home-links",      /* native/pop_separate.h's sandbox path */
};
#define HL_INSTALL_TIMEOUT_S 180
#define HL_REGISTER_TIMEOUT_S 15

/* The installer's interfaces, as PS4 homebrew uses them (Itemzflow's installer, docs/HOME_TILES.md). */
struct hl_bgft_param
{
    int user_id;
    int entitlement_type;
    const char *id;
    const char *content_url;
    const char *content_ex_url;
    const char *content_name;
    const char *icon_path;
    const char *sku_id;
    int option;
    const char *playgo_scenario_id;
    const char *release_date;
    const char *package_type;
    const char *package_sub_type;
    unsigned long package_size;
};
struct hl_bgft_param_ex
{
    struct hl_bgft_param param;
    unsigned int slot;
};
struct hl_bgft_progress
{
    unsigned int bits;
    int error_result;
    unsigned long length, transferred, length_total, transferred_total;
    unsigned int num_index, num_total, rest_sec, rest_sec_total;
    int preparing_percent, local_copy_percent;
};
struct hl_bgft_init
{
    void *heap;
    size_t size;
};
#define HL_BGFT_OPTION_DISABLE_CDN_QUERY_PARAM 0x10000
#define HL_BGFT_HEAP (1024 * 1024)

static struct
{
    int (*inst_init)( void );
    int (*inst_exists)( const char *title, int *flag );
    int (*inst_uninstall)( const char *title );
    int (*bgft_init)( struct hl_bgft_init * );
    int (*bgft_register)( struct hl_bgft_param_ex *, int *task );
    int (*bgft_start)( int task );
    int (*bgft_progress)( int task, struct hl_bgft_progress * );
    int ready;      /* 1 ready, -1 failed, 0 not tried */
} services;
static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;   /* one create or remove at a time */

static int module_handle( unsigned internal, const char *name )
{
    static const char *const dirs[] = { "/system/common/lib/", "/system/priv/lib/" };
    char path[96];
    int loaded = sceSysmoduleLoadModuleInternal( internal ), handle = -1;
    for (unsigned i = 0; i < sizeof(dirs) / sizeof(dirs[0]) && handle < 0; i++)
    {
        snprintf( path, sizeof(path), "%s%s", dirs[i], name );
        handle = sceKernelLoadStartModule( path, 0, NULL, 0, NULL, NULL );
    }
    fprintf( stderr, "PWHOMELINK module name=%s sysmodule=%#x handle=%#x\n", name, (unsigned)loaded, (unsigned)handle );
    return handle;
}

static int resolve( int handle, const char *name, void *out )
{
    void *address = NULL;
    int rc = handle >= 0 ? sceKernelDlsym( handle, name, &address ) : -1;
    if (rc || !address) fprintf( stderr, "PWHOMELINK missing symbol=%s rc=%#x\n", name, (unsigned)rc );
    memcpy( out, &address, sizeof(address) );
    return address != NULL;
}

static int services_ready( void )
{
    static struct hl_bgft_init init;
    int inst, bgft, ok = 1, rc;
    if (services.ready) return services.ready > 0;
    inst = module_handle( ORBIS_SYSMODULE_INTERNAL_APP_INST_UTIL, "libSceAppInstUtil.sprx" );
    bgft = module_handle( ORBIS_SYSMODULE_INTERNAL_BGFT, "libSceBgft.sprx" );
    ok &= resolve( inst, "sceAppInstUtilInitialize", &services.inst_init );
    ok &= resolve( inst, "sceAppInstUtilAppExists", &services.inst_exists );
    ok &= resolve( inst, "sceAppInstUtilAppUnInstall", &services.inst_uninstall );
    ok &= resolve( bgft, "sceBgftServiceInit", &services.bgft_init );
    ok &= resolve( bgft, "sceBgftServiceIntDownloadRegisterTaskByStorageEx", &services.bgft_register );
    ok &= resolve( bgft, "sceBgftServiceDownloadStartTask", &services.bgft_start );
    ok &= resolve( bgft, "sceBgftServiceDownloadGetProgress", &services.bgft_progress );
    if (ok)
    {
        rc = services.inst_init();
        fprintf( stderr, "PWHOMELINK appinstutil_init rc=%#x\n", (unsigned)rc );
        ok = !rc;
    }
    if (ok)
    {
        init.size = HL_BGFT_HEAP;
        init.heap = calloc( 1, init.size );
        rc = init.heap ? services.bgft_init( &init ) : -1;
        fprintf( stderr, "PWHOMELINK bgft_init rc=%#x\n", (unsigned)rc );
        ok = !rc;
    }
    services.ready = ok ? 1 : -1;
    return ok;
}

/* 1 installed, 0 not, -1 unknown */
static int installed( const char *tile )
{
    int flag = 0, rc;
    if (!services_ready()) return -1;
    rc = services.inst_exists( tile, &flag );
    return rc ? -1 : flag != 0;
}

static void tile_path( const char *tile, char *out, size_t size ) { snprintf( out, size, HL_TILES "/%s.txt", tile ); }
/* a tile's record goes: with it, its picture kept next to it (HL_TILES/<tile>.png, the start screen's) */
static void drop_record( const char *tile )
{
    char path[128];
    tile_path( tile, path, sizeof(path) );
    unlink( path );
    snprintf( path, sizeof(path), HL_TILES "/%s.png", tile );
    unlink( path );
}
static void staged_path( const char *dir, const char *tile, char *out, size_t size )
{
    snprintf( out, size, "%s/" HL_STAGED_PREFIX "%s.pkg", dir, tile );
}

/* a file's text (at most size-1 bytes); 1 when read */
static int read_text( const char *path, char *out, size_t size )
{
    int fd = open( path, O_RDONLY );
    ssize_t got;
    if (fd < 0) return 0;
    got = read( fd, out, size - 1 );
    close( fd );
    if (got < 0) return 0;
    out[got] = 0;
    return 1;
}

/* data to path through path.tmp and a rename */
static int write_data( const char *path, const void *data, size_t length )
{
    char tmp[256];
    int fd, ok;
    snprintf( tmp, sizeof(tmp), "%s.tmp", path );
    fd = open( tmp, O_WRONLY | O_CREAT | O_TRUNC, 0644 );
    if (fd < 0) return 0;
    ok = write( fd, data, length ) == (ssize_t)length && !fsync( fd );
    close( fd );
    ok = ok && !rename( tmp, path );
    if (!ok) unlink( tmp );
    return ok;
}
static int write_text( const char *path, const char *text ) { return write_data( path, text, strlen( text ) ); }

static int read_tile( const char *tile, struct hl_tile *out )
{
    char path[128], text[4096];
    tile_path( tile, path, sizeof(path) );
    return read_text( path, text, sizeof(text) ) && hl_tile_parse( text, out ) == HL_OK && !strcmp( out->tile, tile );
}

/* the record of appid's tile; 1 when there is one */
static int find_tile( unsigned long appid, struct hl_tile *out )
{
    char tile[10];
    for (unsigned slot = 1; slot <= 99 && hl_tile_id( slot, tile ); slot++)
        if (read_tile( tile, out ) && out->appid == appid && out->kind == hl_kind_of( appid )) return 1;
    return 0;
}

/* The forwarder's folder, found once: the package does not change while the title runs, and Big Picture asks on
 * every draw of a game page. */
#define HL_PACKAGE_DIRS (sizeof(hl_package_dirs) / sizeof(hl_package_dirs[0]))
/* a mutex, not pthread_once: the kernel's pthread_once writes 16 bytes into the SDK's 4-byte pthread_once_t
 * (platform/ps4/pw_wine_once.c, W093) */
static pthread_mutex_t packages_lock = PTHREAD_MUTEX_INITIALIZER;
static int packages_looked;
static const char *packages_dir;

static void find_packages( void )
{
    char path[160];
    struct stat st;
    int errors[HL_PACKAGE_DIRS] = {0};
    unsigned i;
    for (i = 0; i < HL_PACKAGE_DIRS && !packages_dir; i++)
    {
        snprintf( path, sizeof(path), "%s/forwarder/eboot.bin", hl_package_dirs[i] );
        errno = 0;
        if (!stat( path, &st )) packages_dir = hl_package_dirs[i];
        else errors[i] = errno;
    }
    if (!packages_dir)
    {
        fprintf( stderr, "PWHOMELINK available=0 reason=no_forwarder errno=%d,%d,%d dirs=%s,%s,%s\n", errors[0],
                 errors[1], errors[2], hl_package_dirs[0], hl_package_dirs[1], hl_package_dirs[2] );
        return;
    }
    fprintf( stderr, "PWHOMELINK available=1 packages=%s\n", packages_dir );
}

/* 1 when this build carries the forwarder's files */
static int forwarder_ready( void )
{
    int ready;
    pthread_mutex_lock( &packages_lock );
    if (!packages_looked) find_packages();
    packages_looked = 1;
    ready = packages_dir != NULL;
    pthread_mutex_unlock( &packages_lock );
    return ready;
}

static int slot_taken( const char *tile, void *context )
{
    char path[128];
    struct stat st;
    (void)context;
    tile_path( tile, path, sizeof(path) );
    if (!stat( path, &st ))
    {
        /* ours, unless it was deleted from the Home screen: then the record goes and the slot is free (05.24 review:
         * four records of deleted tiles said "all tiles in use" with none on Home) */
        if (installed( tile )) return 1;
        drop_record( tile );
        fprintf( stderr, "PWHOMELINK reconcile tile=%s slot absent record_removed\n", tile );
        return 0;
    }
    return installed( tile ) != 0;      /* installed without our record, or unknown: never reuse */
}

static void say( char *message, size_t size, const char *text ) { if (message && size) snprintf( message, size, "%s", text ); }

/* 1 with appid's tile ID in tile, when OrbisDesk made one; installed (when not NULL): 1, 0 or -1 unknown */
int pw_home_link_lookup( unsigned long appid, char tile[10], int *is_installed );
int pw_home_link_lookup( unsigned long appid, char tile[10], int *is_installed )
{
    struct hl_tile record;
    int found;
    pthread_mutex_lock( &lock );
    found = find_tile( appid, &record );
    if (found)
    {
        /* a tile deleted from the Home screen is not this game's tile any more: its record goes, so the game's page
         * offers ADD TO PS4 HOME again (05.24 review: it kept showing REMOVE PS4 TILE). Unknown (-1) keeps it. */
        int state = installed( record.tile );
        if (!state)
        {
            drop_record( record.tile );
            fprintf( stderr, "PWHOMELINK reconcile tile=%s appid=%lu absent record_removed\n", record.tile, appid );
            found = 0;
        }
        else memcpy( tile, record.tile, 10 );
        if (is_installed) *is_installed = state;
    }
    pthread_mutex_unlock( &lock );
    return found;
}

/* 1 when this build can make tiles (it carries the forwarder's files) */
int pw_home_link_available( void );
int pw_home_link_available( void ) { return forwarder_ready(); }

/* ---- the tile's own package, made here (native/home_link_pkg.c, docs/HOME_TILES.md) ---- */

/* the forwarder's own files, bundled by tools/build-wine-hardware.py */
static const char *const hl_forwarder_files[] = {
    "eboot.bin", "sce_module/libc.prx", "sce_module/libSceFios2.prx", "sce_sys/about/right.sprx" };
#define HL_FORWARDER_FILES (sizeof(hl_forwarder_files) / sizeof(hl_forwarder_files[0]))
#define HL_FORWARDER_MAX (8u << 20)
#define HL_ICON_MAX (4u << 20)
/* OrbisDesk's icon, bundled with them: the picture of a game that has none */
#define HL_DEFAULT_ICON "sce_sys/icon0.png"

/* the title's own stat: the SDK's struct stat is not the kernel's layout (platform/ps4/pw_wine_platform.c) */
int pw_wine_stat( const char *path, struct stat *out );

static long long file_size( const char *path )
{
    struct stat st;
    return pw_wine_stat( path, &st ) ? -1 : (long long)st.st_size;
}

/* a file into a new buffer of at most max bytes; NULL when absent or larger */
static unsigned char *read_file( const char *path, size_t max, size_t *size )
{
    long long bytes = file_size( path );
    unsigned char *data;
    int fd;
    ssize_t got;
    if (bytes <= 0 || (unsigned long long)bytes > max) return NULL;
    if (!(data = malloc( (size_t)bytes ))) return NULL;
    fd = open( path, O_RDONLY );
    got = fd >= 0 ? read( fd, data, (size_t)bytes ) : -1;
    if (fd >= 0) close( fd );
    if (got != bytes) { free( data ); return NULL; }
    *size = (size_t)bytes;
    return data;
}

/* writes tile's package to out: the forwarder's files, home-link-tile.txt, the game's name as TITLE and png as
 * icon0.png (OrbisDesk's when png is not a 512x512 PNG; *own_icon says which). 1, or 0 with why. */
static int generate_package( const struct hl_tile *record, const unsigned char *png, size_t png_size, const char *out,
                             int *own_icon, char *why, size_t why_size )
{
    static const char *const dirs[] = { "assets/audio", "assets/fonts", "assets/images", "assets/misc", "assets/videos" };
    struct hlp_file files[HL_FORWARDER_FILES + 2];
    unsigned char *data[HL_FORWARDER_FILES] = {0}, *fallback = NULL;
    char path[256], content[37], title[128], tile_text[16];
    struct hlp_params params;
    struct tm now;
    time_t seconds = time( NULL );
    size_t i, count = 0;
    int ok = 0;

    *own_icon = png && hl_png_ok( png, png_size, HL_ICON_SIZE, HL_ICON_SIZE );
    if (!packages_dir) { snprintf( why, why_size, "the forwarder's files are missing" ); return 0; }
    if (!hl_content_id( record->tile, content )) { snprintf( why, why_size, "bad tile ID" ); return 0; }
    if (!*own_icon)
    {
        size_t size = 0;
        snprintf( path, sizeof(path), "%s/forwarder/" HL_DEFAULT_ICON, packages_dir );
        if (!(fallback = read_file( path, HL_ICON_MAX, &size )) || !hl_png_ok( fallback, size, HL_ICON_SIZE, HL_ICON_SIZE ))
        {
            snprintf( why, why_size, "no picture: %s missing or not 512x512", path );
            goto done;
        }
        png = fallback;
        png_size = size;
    }
    if (!hl_title_clip( record->name, title, sizeof(title) )) snprintf( title, sizeof(title), "%s", record->tile );
    for (i = 0; i < HL_FORWARDER_FILES; i++)
    {
        size_t size = 0;
        snprintf( path, sizeof(path), "%s/forwarder/%s", packages_dir, hl_forwarder_files[i] );
        if (!(data[i] = read_file( path, HL_FORWARDER_MAX, &size )))
        {
            snprintf( why, why_size, "missing %s", path );
            goto done;
        }
        files[count++] = (struct hlp_file){ hl_forwarder_files[i], data[i], size };
    }
    snprintf( tile_text, sizeof(tile_text), "%s\n", record->tile );     /* the forwarder's ID (tools/build-home-forwarder.py) */
    files[count++] = (struct hlp_file){ "home-link-tile.txt", tile_text, strlen( tile_text ) };
    files[count++] = (struct hlp_file){ "sce_sys/icon0.png", png, png_size };
    gmtime_r( &seconds, &now );
    memset( &params, 0, sizeof(params) );
    params.content_id = content;
    params.title_id = record->tile;
    params.title = title;
    params.version = "01.00";
    params.date_yyyymmdd = (unsigned)((now.tm_year + 1900) * 10000 + (now.tm_mon + 1) * 100 + now.tm_mday);
    params.time_hhmmss = (unsigned)(now.tm_hour * 10000 + now.tm_min * 100 + now.tm_sec);
    params.dirs = dirs;
    params.dir_count = sizeof(dirs) / sizeof(dirs[0]);
    ok = !hlp_build( &params, files, count, out, why, why_size );
done:
    for (i = 0; i < HL_FORWARDER_FILES; i++) free( data[i] );
    free( fallback );
    return ok;
}

/* Creates appid's tile, starting exe with args in dir (what its desktop shortcut starts). 0 and the tile ID in
 * message, or -1 and why in message. Waits for the installer: call it with a busy screen. */
int pw_home_link_create( unsigned long appid, const char *name, const char *exe, const char *args, const char *dir,
                         char *message, size_t size );
int pw_home_link_create_icon( unsigned long appid, const char *name, const char *exe, const char *args, const char *dir,
                              const unsigned char *png, size_t png_size, char *message, size_t size );
int pw_home_link_create( unsigned long appid, const char *name, const char *exe, const char *args, const char *dir,
                         char *message, size_t size )
{
    return pw_home_link_create_icon( appid, name, exe, args, dir, NULL, 0, message, size );
}

/* As pw_home_link_create, with the tile's 512x512 icon0.png (NULL or another size: OrbisDesk's icon). The tile is a
 * package made here with the game's name and picture and a title ID of its own (HL_GENERATED_FIRST..LAST). */
int pw_home_link_create_icon( unsigned long appid, const char *name, const char *exe, const char *args, const char *dir,
                              const unsigned char *png, size_t png_size, char *message, size_t size )
{
    struct hl_tile record;
    struct hl_bgft_param_ex param;
    struct hl_bgft_progress progress;
    char text[4096], record_file[128], staged[128], staged_url[160], content_name[160], why[192] = "";
    unsigned slot;
    int task = -1, rc, state, result = -1, made = 0, own_icon = 0;
    unsigned long long began;
    time_t start;

    pthread_mutex_lock( &lock );
    if (find_tile( appid, &record ))
    {
        state = installed( record.tile );
        if (state > 0)
        {
            snprintf( message, size, "This game already has a PS4 Home tile (%s).", record.tile );
            pthread_mutex_unlock( &lock );
            return 0;
        }
        if (!state)     /* deleted from the Home screen meanwhile: the record goes, and the slot is free again */
        {
            drop_record( record.tile );
            fprintf( stderr, "PWHOMELINK reconcile tile=%s appid=%lu absent record_removed\n", record.tile, appid );
        }
    }
    memset( &record, 0, sizeof(record) );
    record.version = HL_TILE_VERSION;
    record.appid = appid;
    record.kind = hl_kind_of( appid );  /* a non-Steam game's NonSteamId: the record says kind=nonsteam */
    if (!hl_value_ok( name ? name : "", sizeof(record.name) )) name = "";
    snprintf( record.name, sizeof(record.name), "%s", name ? name : "" );
    if (!exe || !hl_windows_path_ok( exe ) || !hl_value_ok( args ? args : "", sizeof(record.args) ) ||
        (dir && *dir && !hl_windows_path_ok( dir )))
    {
        say( message, size, "This game's launch target cannot start from a tile." );
        goto done;
    }
    snprintf( record.exe, sizeof(record.exe), "%s", exe );
    snprintf( record.args, sizeof(record.args), "%s", args ? args : "" );
    snprintf( record.dir, sizeof(record.dir), "%s", dir ? dir : "" );
    {
        char next[4096], context[512];
        if (hl_next_files( &record, next, sizeof(next), context, sizeof(context) ) != HL_OK)
        {
            say( message, size, "This game's command line is too long for a tile." );
            goto done;
        }
    }
    if (!services_ready())
    {
        say( message, size, "The PS4 installer services are not available." );
        goto done;
    }
    if (!forwarder_ready())
    {
        say( message, size, "This OrbisDesk build cannot make tiles: the tile program's files are missing." );
        goto done;
    }
    mkdir( "/data/orbisdesk", 0777 );
    mkdir( HL_DIR, 0777 );      /* the forwarder writes its request here, as its own user */
    chmod( HL_DIR, 0777 );
    mkdir( HL_TILES, 0755 );
    mkdir( HL_STAGING, 0777 );
    /* a title ID of its own, past the ready-made tiles of builds up to 05.31, never one installed (slot_taken) */
    began = (unsigned long long)sceKernelGetProcessTime();
    slot = hl_slot_pick_range( HL_GENERATED_FIRST, HL_GENERATED_LAST, slot_taken, NULL );
    if (!slot) snprintf( why, sizeof(why), "no free ID in %u..%u", HL_GENERATED_FIRST, HL_GENERATED_LAST );
    else
    {
        hl_tile_id( slot, record.tile );
        staged_path( HL_STAGING, record.tile, staged, sizeof(staged) );
        made = generate_package( &record, png, png_size, staged, &own_icon, why, sizeof(why) );
        if (!made) unlink( staged );
    }
    fprintf( stderr, "PWHOMELINK generate appid=%lu tile=%s ok=%d icon=%s bytes=%lld ms=%llu why=%s\n", appid,
             slot ? record.tile : "-", made, own_icon ? "game" : "orbisdesk",
             made ? file_size( staged ) : -1LL,     /* the title's stat: 05.31's libc stat read 12992 for 6.6 MB */
             ((unsigned long long)sceKernelGetProcessTime() - began) / 1000ull, why[0] ? why : "-" );
    if (!slot)
    {
        snprintf( message, size, "Every tile ID (%u) is in use: remove a tile first.",
                  HL_GENERATED_LAST - HL_GENERATED_FIRST + 1 );
        goto done;
    }
    if (!made)
    {
        snprintf( message, size, "Could not make the tile's package: %s.", why );
        goto done;
    }
    tile_path( record.tile, record_file, sizeof(record_file) );
    if (!hl_tile_format( &record, text, sizeof(text) ) || !write_text( record_file, text ))
    {
        snprintf( message, size, "Could not write the tile's record (errno %d).", errno );
        unlink( staged );
        goto done;
    }
    /* the game's picture, for OrbisDesk's start screen from this tile (native/home_link_cover.c); none: the logo */
    {
        char cover[128];
        snprintf( cover, sizeof(cover), HL_TILES "/%s.png", record.tile );
        if (!own_icon) unlink( cover );
        else if (!write_data( cover, png, png_size ))
            fprintf( stderr, "PWHOMELINK cover tile=%s kept=0 errno=%d\n", record.tile, errno );
    }

    memset( &param, 0, sizeof(param) );
    snprintf( content_name, sizeof(content_name), "OrbisDesk: %s", record.name[0] ? record.name : record.tile );
    param.param.entitlement_type = 5;
    param.param.id = "";
    staged_path( HL_STAGING_SYSTEM, record.tile, staged_url, sizeof(staged_url) );
    fprintf( stderr, "PWHOMELINK stage tile=%s file=%s url=%s\n", record.tile, staged, staged_url );
    param.param.content_url = staged_url;
    param.param.content_name = content_name;
    param.param.icon_path = "/update/fakepic.png";
    param.param.playgo_scenario_id = "0";
    param.param.option = HL_BGFT_OPTION_DISABLE_CDN_QUERY_PARAM;
    rc = services.bgft_register( &param, &task );
    fprintf( stderr, "PWHOMELINK bgft_register tile=%s rc=%#x task=%d\n", record.tile, (unsigned)rc, task );
    if (rc)
    {
        snprintf( message, size, "The PS4 refused to install the tile (0x%08x).", (unsigned)rc );
        unlink( record_file );
        unlink( staged );
        goto done;
    }
    rc = services.bgft_start( task );
    fprintf( stderr, "PWHOMELINK bgft_start task=%d rc=%#x\n", task, (unsigned)rc );
    if (rc)
    {
        snprintf( message, size, "The PS4 did not start the tile's installation (0x%08x).", (unsigned)rc );
        goto done;      /* the record stays: the task may exist, and removal reconciles */
    }
    start = time( NULL );
    for (;;)
    {
        memset( &progress, 0, sizeof(progress) );
        rc = services.bgft_progress( task, &progress );
        if (rc || progress.error_result)
        {
            fprintf( stderr, "PWHOMELINK bgft_progress rc=%#x error=%#x\n", (unsigned)rc, (unsigned)progress.error_result );
            snprintf( message, size, "The tile's installation failed (0x%08x). Delete it from the PS4's Downloads "
                      "before trying again.", (unsigned)(rc ? rc : progress.error_result) );
            /* the task failed, nothing was installed: the slot is free again (the failed entry stays in the
             * PS4's Downloads, and until it is deleted the system refuses this package, CE-38603-0) */
            unlink( record_file );
            unlink( staged );
            goto done;
        }
        if (progress.length && progress.transferred >= progress.length) break;
        if (time( NULL ) - start > HL_INSTALL_TIMEOUT_S)
        {
            say( message, size, "The tile's installation is taking too long; see the PS4's notifications." );
            goto done;
        }
        sceKernelUsleep( 250000 );
    }
    fprintf( stderr, "PWHOMELINK bgft_done task=%d bytes=%lu s=%lld\n", task, progress.transferred,
             (long long)(time( NULL ) - start) );
    for (start = time( NULL ); (state = installed( record.tile )) <= 0 && time( NULL ) - start <= HL_REGISTER_TIMEOUT_S;)
        sceKernelUsleep( 250000 );
    fprintf( stderr, "PWHOMELINK create tile=%s appid=%lu installed=%d\n", record.tile, appid, state );
    if (state <= 0)
    {
        say( message, size, "The installer finished, but the PS4 does not list the tile yet." );
        goto done;
    }
    unlink( staged );
    snprintf( message, size, "Tile %s is on the PS4 Home screen.", record.tile );
    result = 0;
done:
    pthread_mutex_unlock( &lock );
    return result;
}

/* Removes appid's tile: only a title OrbisDesk's record names for this game. 0, or -1 and why in message. */
int pw_home_link_remove( unsigned long appid, char *message, size_t size );
int pw_home_link_remove( unsigned long appid, char *message, size_t size )
{
    struct hl_tile record;
    char record_file[128], staged[128];
    int state, rc, result = -1;
    time_t start;

    pthread_mutex_lock( &lock );
    if (!find_tile( appid, &record ) || !hl_tile_id_valid( record.tile ))
    {
        say( message, size, "This game has no PS4 Home tile made by OrbisDesk." );
        goto done;
    }
    tile_path( record.tile, record_file, sizeof(record_file) );
    staged_path( HL_STAGING, record.tile, staged, sizeof(staged) );
    state = installed( record.tile );
    fprintf( stderr, "PWHOMELINK remove tile=%s appid=%lu installed=%d\n", record.tile, appid, state );
    if (state < 0)
    {
        say( message, size, "The PS4 installer services are not available." );
        goto done;
    }
    if (state > 0)
    {
        rc = services.inst_uninstall( record.tile );
        fprintf( stderr, "PWHOMELINK uninstall tile=%s rc=%#x\n", record.tile, (unsigned)rc );
        if (rc)
        {
            snprintf( message, size, "The PS4 refused to remove tile %s (0x%08x). Close it if it is running.",
                      record.tile, (unsigned)rc );
            goto done;
        }
        for (start = time( NULL ); (state = installed( record.tile )) > 0 && time( NULL ) - start <= HL_REGISTER_TIMEOUT_S;)
            sceKernelUsleep( 250000 );
        if (state != 0)
        {
            snprintf( message, size, "Tile %s was removed, but the PS4 still lists it.", record.tile );
            goto done;
        }
    }
    drop_record( record.tile );
    unlink( staged );
    snprintf( message, size, "Tile %s was removed from the PS4 Home screen.", record.tile );
    result = 0;
done:
    pthread_mutex_unlock( &lock );
    return result;
}
