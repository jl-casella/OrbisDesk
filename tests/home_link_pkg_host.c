/* SPDX-License-Identifier: LGPL-3.0-or-later */
/* Host driver of native/home_link_pkg.c (tests/test_home_link_pkg_host.py):
 *     home_link_pkg_host <app_dir> <out.pkg> <title_id> <content_id> <title> [yyyymmdd hhmmss]
 * packages every regular file under app_dir but pkg.gp4, package.log and sce_sys/param.sfo (which the generator
 * makes), with the folders tools/orbis_package.py always declares and the passcode and seed of zeros. */
#define _DEFAULT_SOURCE
#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#include "home_link_pkg.h"

struct list
{
    struct hlp_file *file;
    size_t files, file_cap;
    char **dir;
    size_t dirs, dir_cap;
};

static void *grow( void *array, size_t *cap, size_t size )
{
    void *grown = realloc( array, (*cap ? 2 * *cap : 16) * size );
    if (!grown)
    {
        fprintf( stderr, "out of memory\n" );
        exit( 1 );
    }
    *cap = *cap ? 2 * *cap : 16;
    return grown;
}

static unsigned char *load( const char *path, size_t *size )
{
    FILE *f = fopen( path, "rb" );
    unsigned char *data;
    long length;
    if (!f || fseek( f, 0, SEEK_END ) || (length = ftell( f )) < 0 || fseek( f, 0, SEEK_SET ))
    {
        fprintf( stderr, "cannot read %s\n", path );
        exit( 1 );
    }
    data = malloc( length ? (size_t)length : 1 );
    if (!data || fread( data, 1, (size_t)length, f ) != (size_t)length)
    {
        fprintf( stderr, "cannot read %s\n", path );
        exit( 1 );
    }
    fclose( f );
    *size = (size_t)length;
    return data;
}

/* relative: the package path of folder ("" for app_dir itself) */
static void walk( struct list *l, const char *folder, const char *relative )
{
    DIR *d = opendir( folder );
    struct dirent *e;
    if (!d)
    {
        fprintf( stderr, "cannot list %s\n", folder );
        exit( 1 );
    }
    while ((e = readdir( d )))
    {
        char full[4096], package[1024];
        struct stat st;
        if (!strcmp( e->d_name, "." ) || !strcmp( e->d_name, ".." )) continue;
        snprintf( full, sizeof(full), "%s/%s", folder, e->d_name );
        snprintf( package, sizeof(package), "%s%s%s", relative, *relative ? "/" : "", e->d_name );
        if (stat( full, &st ))
        {
            fprintf( stderr, "cannot stat %s\n", full );
            exit( 1 );
        }
        if (S_ISDIR( st.st_mode ))
        {
            if (l->dirs == l->dir_cap) l->dir = grow( l->dir, &l->dir_cap, sizeof(*l->dir) );
            l->dir[l->dirs++] = strdup( package );
            walk( l, full, package );
        }
        else if (S_ISREG( st.st_mode ))
        {
            if (!strcmp( package, "pkg.gp4" ) || !strcmp( package, "package.log" ) || !strcmp( package, "sce_sys/param.sfo" )) continue;
            if (l->files == l->file_cap) l->file = grow( l->file, &l->file_cap, sizeof(*l->file) );
            l->file[l->files].path = strdup( package );
            l->file[l->files].data = load( full, &l->file[l->files].size );
            l->files++;
        }
    }
    closedir( d );
}

int main( int argc, char **argv )
{
    static const char *const always[] = { "sce_sys/about", "sce_module", "assets/audio", "assets/fonts", "assets/images",
                                          "assets/misc", "assets/videos" };
    struct list l = { 0 };
    struct hlp_params p = { 0 };
    char why[256];
    int status;
    if (argc != 6 && argc != 8)
    {
        fprintf( stderr, "usage: %s <app_dir> <out.pkg> <title_id> <content_id> <title> [yyyymmdd hhmmss]\n", argv[0] );
        return 2;
    }
    for (size_t i = 0; i < sizeof(always) / sizeof(always[0]); i++)
    {
        if (l.dirs == l.dir_cap) l.dir = grow( l.dir, &l.dir_cap, sizeof(*l.dir) );
        l.dir[l.dirs++] = strdup( always[i] );
    }
    walk( &l, argv[1], "" );
    p.title_id = argv[3];
    p.content_id = argv[4];
    p.title = argv[5];
    p.version = "01.00";
    p.date_yyyymmdd = argc == 8 ? (unsigned)strtoul( argv[6], NULL, 10 ) : 20261201;
    p.time_hhmmss = argc == 8 ? (unsigned)strtoul( argv[7], NULL, 10 ) : 34114;
    p.dirs = (const char *const *)l.dir;
    p.dir_count = l.dirs;
    status = hlp_build( &p, l.file, l.files, argv[2], why, sizeof(why) );
    if (status) fprintf( stderr, "hlp_build failed: %s\n", why );
    for (size_t i = 0; i < l.files; i++)
    {
        free( (void *)l.file[i].path );
        free( (void *)l.file[i].data );
    }
    for (size_t i = 0; i < l.dirs; i++) free( l.dir[i] );
    free( l.file );
    free( l.dir );
    return status ? 1 : 0;
}
