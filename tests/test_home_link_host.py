#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Host check of native/home_link.h, the formats of PS4 Home-screen tiles (docs/HOME_TILES.md).

Compiled with ASan/UBSan:
- tile and content IDs, and that OrbisDesk's, probe and commercial IDs are refused;
- param.sfo reading, from images written here as PkgTool writes them, and from damaged ones;
- the forwarder's request: round trip, every refusal, freshness;
- OrbisDesk's tile record: round trip and refused paths;
- command lines split as pw_hw_switch_program splits them (W265), and next.txt / next-context.txt written from a record;
- the session marker and slot allocation.
Not a console test: the forwarder, the launch and the installer are checked by the hardware run in docs/HOME_TILES.md.
"""
import pathlib, struct, subprocess, sys, tempfile

ROOT = pathlib.Path(__file__).resolve().parents[1]


def sfo(entries, magic=b'\0PSF'):
    """A param.sfo image: entries are (key, value) with str (UTF-8, fmt 0x0204) or int (fmt 0x0404) values."""
    keys = b''
    data = b''
    index = b''
    for key, value in entries:
        if isinstance(value, int):
            raw, fmt, length, size = struct.pack('<I', value), 0x0404, 4, 4
        else:
            raw = value.encode() + b'\0'
            fmt, length = 0x0204, len(raw)
            size = (len(raw) + 3) & ~3
            raw = raw.ljust(size, b'\0')
        index += struct.pack('<HHIII', len(keys), fmt, length, size, len(data))
        keys += key.encode() + b'\0'
        data += raw
    keys = keys.ljust((len(keys) + 3) & ~3, b'\0')
    key_start = 20 + len(index)
    return magic + struct.pack('<IIII', 0x101, key_start, key_start + len(keys), len(entries)) + index + keys + data


DRIVER = r'''
#include <assert.h>
#include "home_link.h"

static char *slurp( const char *path, size_t *size )
{
    FILE *f = fopen( path, "rb" );
    char *buffer;
    assert( f );
    fseek( f, 0, SEEK_END ); *size = (size_t)ftell( f ); fseek( f, 0, SEEK_SET );
    buffer = malloc( *size ? *size : 1 );
    assert( fread( buffer, 1, *size, f ) == *size );
    fclose( f );
    return buffer;
}

static int sfo_id( const char *path, char out[10] )
{
    size_t size;
    unsigned char *image = (unsigned char *)slurp( path, &size );
    int ok = hl_sfo_title_id( image, size, out );
    free( image );
    return ok;
}

static int request( const char *text )
{
    char copy[512];
    struct hl_request r;
    snprintf( copy, sizeof(copy), "%s", text );
    return hl_request_parse( copy, &r );
}

static int tile_text( const char *text, struct hl_tile *t )
{
    static char copy[4096];
    snprintf( copy, sizeof(copy), "%s", text );
    return hl_tile_parse( copy, t );
}

static int taken_odd( const char *tile, void *context ) { (void)context; return (tile[8] - '0') % 2; }
static int taken_all( const char *tile, void *context ) { (void)tile; (void)context; return 1; }

int main( int argc, char **argv )
{
    char id[10], content[37], text[2048], next[4096], context[512], args[HL_MAX_ARGS][HL_PATH];
    struct hl_request r, back;
    struct hl_tile t, tb, ns;
    (void)argc;

    /* IDs */
    assert( hl_tile_id_valid( "ORBL00001" ) && hl_tile_id_valid( "ORBL99999" ) );
    assert( !hl_tile_id_valid( "ORBL00000" ) && !hl_tile_id_valid( "ORBW00002" ) && !hl_tile_id_valid( "ORBB00001" ) );
    assert( !hl_tile_id_valid( "CUSA12345" ) && !hl_tile_id_valid( "ORBL0001" ) && !hl_tile_id_valid( "ORBL0000a" ) );
    assert( !hl_tile_id_valid( "ORBL000012" ) && !hl_tile_id_valid( NULL ) && !hl_tile_id_valid( "orbl00001" ) );
    assert( hl_tile_id( 7, id ) && !strcmp( id, "ORBL00007" ) && !hl_tile_id( 0, id ) && !hl_tile_id( 100000, id ) );
    assert( hl_content_id( "ORBL00007", content ) && !strcmp( content, "IV0000-ORBL00007_00-ORBISDESKLK00007" ) );
    assert( strlen( content ) == 36 && !hl_content_id( "ORBW00002", content ) );

    /* param.sfo */
    assert( sfo_id( argv[1], id ) && !strcmp( id, "ORBL00007" ) );   /* as package_app writes it */
    assert( !sfo_id( argv[2], id ) );                                  /* OrbisDesk's own */
    assert( !sfo_id( argv[3], id ) && !sfo_id( argv[4], id ) );        /* bad magic, truncated */
    assert( !sfo_id( argv[5], id ) && !sfo_id( argv[6], id ) );        /* TITLE_ID as an integer, none */
    assert( !sfo_id( argv[7], id ) );                                  /* an entry's data past the end */

    /* the request */
    memset( &r, 0, sizeof(r) );
    r.version = HL_REQUEST_VERSION; strcpy( r.id, "0123456789abcdef" ); strcpy( r.tile, "ORBL00003" ); r.time = 1764500000;
    assert( hl_request_format( &r, text, sizeof(text) ) );
    assert( hl_request_parse( text, &back ) == HL_OK && !memcmp( &r, &back, sizeof(r) ) );
    assert( request( "version=1\r\nrequest=0123abcd\r\ntile=ORBL00003\r\ntime=5\r\n" ) == HL_OK );
    assert( request( "version=1\nrequest=0123abcd\ntile=ORBL00003\n" ) == HL_BAD_FORMAT );                  /* no time */
    assert( request( "version=1\nrequest=0123abcd\ntile=ORBL00003\ntime=5\ntime=6\n" ) == HL_BAD_FORMAT );   /* twice */
    assert( request( "version=1\nrequest=0123abcd\ntile=ORBL00003\ntime=5\nexe=C:\\x.exe\n" ) == HL_BAD_FORMAT );
    assert( request( "version=1\nrequest=0123abcd\ntile=ORBL00003\ntime=5\nno equals\n" ) == HL_BAD_FORMAT );
    assert( request( "version=2\nrequest=0123abcd\ntile=ORBL00003\ntime=5\n" ) == HL_BAD_VERSION );
    assert( request( "version=1\nrequest=0123ABCD\ntile=ORBL00003\ntime=5\n" ) == HL_BAD_ID );
    assert( request( "version=1\nrequest=0123abc\ntile=ORBL00003\ntime=5\n" ) == HL_BAD_ID );
    assert( request( "version=1\nrequest=0123abcd\ntile=ORBW00002\ntime=5\n" ) == HL_BAD_TILE );
    assert( request( "version=1\nrequest=0123abcd\ntile=ORBL00003\ntime=-5\n" ) == HL_BAD_FORMAT );
    assert( request( "version=1\nrequest=0123abcd\ntile=ORBL00003\ntime=5x\n" ) == HL_BAD_FORMAT );
    assert( request( "" ) == HL_BAD_FORMAT );
    assert( hl_request_check( &r, r.time ) == HL_OK && hl_request_check( &r, r.time + HL_REQUEST_TTL ) == HL_OK );
    assert( hl_request_check( &r, r.time + HL_REQUEST_TTL + 1 ) == HL_STALE );
    assert( hl_request_check( &r, r.time - HL_REQUEST_SKEW ) == HL_OK );
    assert( hl_request_check( &r, r.time - HL_REQUEST_SKEW - 1 ) == HL_FUTURE );

    /* the tile record */
    memset( &t, 0, sizeof(t) );
    t.version = HL_TILE_VERSION; strcpy( t.tile, "ORBL00003" ); t.appid = 12210; strcpy( t.name, "Grand Theft Auto IV" );
    strcpy( t.exe, "Z:\\orbisdesk\\steam-games\\12210\\GTAIV\\GTAIV.exe" );
    strcpy( t.args, "-norestrictions \"-path with spaces\" -frameLimit 30" );
    strcpy( t.dir, "Z:\\orbisdesk\\steam-games\\12210\\GTAIV" );
    assert( hl_tile_format( &t, text, sizeof(text) ) );
    assert( tile_text( text, &tb ) == HL_OK && !memcmp( &t, &tb, sizeof(t) ) );
    assert( tile_text( "version=1\ntile=ORBL00003\nexe=C:\\a.exe\n", &tb ) == HL_OK && !tb.args[0] && !tb.dir[0] );
    assert( tile_text( "version=1\ntile=ORBL00003\nexe=C:a.exe\n", &tb ) == HL_BAD_PATH );
    assert( tile_text( "version=1\ntile=ORBL00003\nexe=/data/a.exe\n", &tb ) == HL_BAD_PATH );
    assert( tile_text( "version=1\ntile=ORBL00003\nexe=C:\\a\\..\\b.exe\n", &tb ) == HL_BAD_PATH );
    assert( tile_text( "version=1\ntile=ORBL00003\nexe=C:\\a.exe\ndir=C:\\games\\..\n", &tb ) == HL_BAD_PATH );
    assert( tile_text( "version=1\ntile=ORBL00003\nexe=C:\\a.exe\ndir=games\n", &tb ) == HL_BAD_PATH );

    /* the record's kind: a Steam record has no kind line (every record made before non-Steam tiles parses as Steam);
     * a non-Steam game's says kind=nonsteam and its ID has the top bit (NonSteamId); the two must agree */
    assert( !strstr( text, "kind=" ) && tb.kind == HL_KIND_STEAM );
    assert( tile_text( "version=1\ntile=ORBL00003\nappid=12210\nname=Grand Theft Auto IV\nexe=C:\\a.exe\nargs=\ndir=\n", &tb ) == HL_OK &&
            tb.kind == HL_KIND_STEAM && tb.appid == 12210 );
    memset( &ns, 0, sizeof(ns) );
    ns.version = HL_TILE_VERSION; strcpy( ns.tile, "ORBL00002" ); ns.appid = 0x8a1b2c3dUL; ns.kind = HL_KIND_NON_STEAM;
    strcpy( ns.name, "Need for Speed Most Wanted" ); strcpy( ns.exe, "E:\\Games\\NFSMW\\speed.exe" ); strcpy( ns.args, "-window" );
    strcpy( ns.dir, "E:\\Games\\NFSMW" );
    assert( hl_tile_format( &ns, text, sizeof(text) ) && strstr( text, "\nkind=nonsteam\n" ) );
    assert( tile_text( text, &tb ) == HL_OK && !memcmp( &ns, &tb, sizeof(ns) ) );
    assert( hl_kind_of( 12210 ) == HL_KIND_STEAM && hl_kind_of( 0x8a1b2c3dUL ) == HL_KIND_NON_STEAM );
    assert( hl_kind_of( 0x7fffffffUL ) == HL_KIND_STEAM );
    ns.kind = HL_KIND_STEAM;                                        /* a non-Steam ID written as Steam */
    assert( !hl_tile_format( &ns, text, sizeof(text) ) );
    ns.appid = 12210; ns.kind = HL_KIND_NON_STEAM;                  /* a Steam ID written as non-Steam */
    assert( !hl_tile_format( &ns, text, sizeof(text) ) );
    assert( tile_text( "version=1\ntile=ORBL00003\nappid=12210\nkind=nonsteam\nexe=C:\\a.exe\n", &tb ) == HL_BAD_FORMAT );
    assert( tile_text( "version=1\ntile=ORBL00003\nappid=2317036605\nexe=C:\\a.exe\n", &tb ) == HL_BAD_FORMAT );
    assert( tile_text( "version=1\ntile=ORBL00003\nappid=2317036605\nkind=steam\nexe=C:\\a.exe\n", &tb ) == HL_BAD_FORMAT );
    assert( tile_text( "version=1\ntile=ORBL00003\nappid=2317036605\nkind=nonsteam\nexe=C:\\a.exe\n", &tb ) == HL_OK &&
            tb.kind == HL_KIND_NON_STEAM );
    assert( tile_text( "version=1\ntile=ORBL00003\nappid=12210\nkind=steam\nexe=C:\\a.exe\n", &tb ) == HL_OK );
    assert( tile_text( "version=1\ntile=ORBL00003\nappid=12210\nkind=epic\nexe=C:\\a.exe\n", &tb ) == HL_BAD_FORMAT );
    assert( tile_text( "version=1\ntile=ORBL00003\nappid=2317036605\nkind=nonsteam\nkind=nonsteam\nexe=C:\\a.exe\n", &tb ) ==
            HL_BAD_FORMAT );
    assert( tile_text( "version=1\ntile=ORBL00003\n", &tb ) == HL_BAD_FORMAT );                      /* no exe */
    assert( tile_text( "version=1\ntile=ORBW00002\nexe=C:\\a.exe\n", &tb ) == HL_BAD_TILE );
    assert( tile_text( "version=9\ntile=ORBL00003\nexe=C:\\a.exe\n", &tb ) == HL_BAD_VERSION );
    assert( tile_text( "version=1\ntile=ORBL00003\nexe=C:\\a.exe\nexe=C:\\b.exe\n", &tb ) == HL_BAD_FORMAT );
    assert( tile_text( "version=1\ntile=ORBL00003\nexe=C:\\a.exe\nappid=x\n", &tb ) == HL_BAD_FORMAT );

    /* command lines, as pw_hw_switch_program splits them (W265) */
    assert( hl_split_args( "/W 1280 /H 720 /FS /REFRESH 60", args ) == 7 && !strcmp( args[6], "60" ) );
    assert( hl_split_args( "  \"a b\"  c\\\\\"d e\" \"\" f\\\"g h\\\\i", args ) == 4 );
    assert( !strcmp( args[0], "a b" ) && !strcmp( args[1], "c\\d e" ) && !strcmp( args[2], "f\"g" ) );
    assert( !strcmp( args[3], "h\\\\i" ) );
    assert( hl_split_args( "\"say \"\"hi\"\"\"", args ) == 1 && !strcmp( args[0], "say \"hi\"" ) );
    assert( hl_split_args( "", args ) == 0 && hl_split_args( "   ", args ) == 0 );
    assert( hl_split_args( "1 2 3 4 5 6 7 8 9 10 11 12 13 14 15 16", args ) == 16 );
    assert( hl_split_args( "1 2 3 4 5 6 7 8 9 10 11 12 13 14 15 16 17", args ) == -1 );
    {
        char longer[HL_PATH + 8];
        memset( longer, 'x', sizeof(longer) - 1 ); longer[sizeof(longer) - 1] = 0;
        assert( hl_split_args( longer, args ) == -1 );
    }

    /* next.txt and next-context.txt */
    assert( hl_next_files( &t, next, sizeof(next), context, sizeof(context) ) == HL_OK );
    assert( !strcmp( next, "Z:\\orbisdesk\\steam-games\\12210\\GTAIV\\GTAIV.exe\n-norestrictions\n-path with spaces\n"
                           "-frameLimit\n30\n" ) );
    assert( !strcmp( context, "dir=Z:\\orbisdesk\\steam-games\\12210\\GTAIV\n" ) );
    t.dir[0] = 0; t.args[0] = 0;
    assert( hl_next_files( &t, next, sizeof(next), context, sizeof(context) ) == HL_OK && !context[0] );
    assert( !strcmp( next, "Z:\\orbisdesk\\steam-games\\12210\\GTAIV\\GTAIV.exe\n" ) );
    strcpy( t.args, "1 2 3 4 5 6 7 8 9 10 11 12 13 14 15 16 17" );
    assert( hl_next_files( &t, next, sizeof(next), context, sizeof(context) ) == HL_TOO_MANY );
    /* steam-open --play waits for the game (it is the title's main program); once */
    strcpy( t.exe, "C:\\orbis\\steam-open.exe" ); strcpy( t.args, "--play 12210" );
    assert( hl_next_files( &t, next, sizeof(next), context, sizeof(context) ) == HL_OK );
    assert( !strcmp( next, "C:\\orbis\\steam-open.exe\n--play\n12210\n--wait\n" ) );
    strcpy( t.args, "--play 12210 --wait" );
    assert( hl_next_files( &t, next, sizeof(next), context, sizeof(context) ) == HL_OK );
    assert( !strcmp( next, "C:\\orbis\\steam-open.exe\n--play\n12210\n--wait\n" ) );
    strcpy( t.args, "--register 12210" );
    assert( hl_next_files( &t, next, sizeof(next), context, sizeof(context) ) == HL_OK );
    assert( !strcmp( next, "C:\\orbis\\steam-open.exe\n--register\n12210\n" ) );
    /* a non-Steam tile: steam-open --play <id> --wait from C:\orbis, and its program in the launch plan */
    {
        struct hl_tile g = t;
        char plan[2048];
        assert( hl_plan_text( &g, plan, sizeof(plan) ) == HL_BAD_FORMAT );   /* a Steam tile has none */
        g.kind = HL_KIND_NON_STEAM; g.appid = 3642753572UL;
        strcpy( g.exe, "E:\\PC\\Need for Speed Most Wanted\\speed2.exe" ); g.args[0] = 0; g.dir[0] = 0;
        assert( hl_next_files( &g, next, sizeof(next), context, sizeof(context) ) == HL_OK );
        assert( !strcmp( next, "C:\\orbis\\steam-open.exe\n--play\n3642753572\n--wait\n" ) );
        assert( !strcmp( context, "dir=C:\\orbis\n" ) );
        assert( hl_plan_text( &g, plan, sizeof(plan) ) == HL_OK );
        assert( !strcmp( plan, "state=ok\nimage=E:\\PC\\Need for Speed Most Wanted\\speed2.exe\n"
                               "command=\"E:\\PC\\Need for Speed Most Wanted\\speed2.exe\"\n"
                               "directory=E:\\PC\\Need for Speed Most Wanted\nini=0\nchosen=0\n" ) );
        strcpy( g.args, "-windowed \"a b\"" ); strcpy( g.dir, "E:\\Saves" );
        assert( hl_plan_text( &g, plan, sizeof(plan) ) == HL_OK );
        assert( !strcmp( plan, "state=ok\nimage=E:\\PC\\Need for Speed Most Wanted\\speed2.exe\n"
                               "command=\"E:\\PC\\Need for Speed Most Wanted\\speed2.exe\" -windowed \"a b\"\n"
                               "directory=E:\\Saves\nini=0\nchosen=0\n" ) );
        strcpy( g.exe, "E:\\game.exe" ); g.args[0] = 0; g.dir[0] = 0;
        assert( hl_plan_text( &g, plan, sizeof(plan) ) == HL_OK && strstr( plan, "\ndirectory=E:\\\n" ) );
        assert( hl_plan_text( &g, plan, 40 ) == HL_BAD_FORMAT );
    }

    /* session marker and slots */
    assert( hl_session_format( "ORBL00003", "0123abcd", text, sizeof(text) ) );
    assert( !strcmp( text, "tile=ORBL00003\nrequest=0123abcd\nexit=home\n" ) );
    assert( HL_GENERATED_FIRST == 5 );      /* ORBL00001-4: the ready-made tiles of builds up to 05.31 */
    assert( hl_slot_pick_range( 1, 8, taken_odd, NULL ) == 2 && hl_slot_pick_range( 1, 8, taken_all, NULL ) == 0 );
    assert( hl_slot_pick_range( HL_GENERATED_FIRST, HL_GENERATED_LAST, taken_odd, NULL ) == 6 );
    assert( hl_slot_pick_range( HL_GENERATED_FIRST, HL_GENERATED_LAST, taken_all, NULL ) == 0 );
    /* a package's TITLE: cut at a character boundary */
    assert( hl_title_clip( "Need for Speed\xe2\x84\xa2", text, 16 ) && !strcmp( text, "Need for Speed" ) );
    assert( hl_title_clip( "Need for Speed\xe2\x84\xa2", text, 18 ) && !strcmp( text, "Need for Speed\xe2\x84\xa2" ) );
    assert( !hl_title_clip( "", text, 16 ) && !hl_title_clip( "\xe2\x84\xa2", text, 3 ) );
    /* a tile's picture: a PNG's signature and IHDR, 512x512 */
    {
        unsigned char png[33] = { 0x89, 'P', 'N', 'G', '\r', '\n', 0x1a, '\n', 0, 0, 0, 13, 'I', 'H', 'D', 'R',
                                  0, 0, 2, 0, 0, 0, 2, 0, 8, 6, 0, 0, 0 };
        assert( hl_png_ok( png, sizeof(png), HL_ICON_SIZE, HL_ICON_SIZE ) );
        assert( !hl_png_ok( png, sizeof(png), 256, 256 ) && !hl_png_ok( png, 32, HL_ICON_SIZE, HL_ICON_SIZE ) );
        assert( !hl_png_ok( NULL, 0, HL_ICON_SIZE, HL_ICON_SIZE ) );
        png[1] = 'J';
        assert( !hl_png_ok( png, sizeof(png), HL_ICON_SIZE, HL_ICON_SIZE ) );
    }
    assert( !strcmp( hl_status_name( HL_STALE ), "stale" ) && !strcmp( hl_status_name( 99 ), "unknown" ) );
    puts( "PASS" );
    return 0;
}
'''

with tempfile.TemporaryDirectory() as t:
    p = pathlib.Path(t)
    base = [('APP_TYPE', 1), ('APP_VER', '01.00'), ('ATTRIBUTE', 0), ('CATEGORY', 'gd'),
            ('CONTENT_ID', 'IV0000-ORBL00007_00-ORBISDESKLK00007'), ('SYSTEM_VER', 0), ('TITLE', 'OrbisDesk link 7')]
    good = sfo(base + [('TITLE_ID', 'ORBL00007'), ('VERSION', '01.00')])
    images = [
        good,
        sfo(base + [('TITLE_ID', 'ORBW00002')]),
        sfo(base + [('TITLE_ID', 'ORBL00007')], magic=b'\0PSG'),
        good[:40],
        sfo(base + [('TITLE_ID', 7)]),
        sfo(base),
    ]
    # an entry pointing past the image: TITLE_ID's data offset moved to the end
    broken = bytearray(good)
    count = struct.unpack_from('<I', broken, 16)[0]
    for i in range(count):
        if broken[struct.unpack_from('<I', broken, 8)[0] + struct.unpack_from('<H', broken, 20 + 16 * i)[0]:].startswith(b'TITLE_ID'):
            struct.pack_into('<I', broken, 20 + 16 * i + 12, len(broken))
    images.append(bytes(broken))
    paths = []
    for i, image in enumerate(images):
        path = p / ('sfo%d' % i)
        path.write_bytes(image)
        paths.append(str(path))
    (p / 'check.c').write_text(DRIVER)
    subprocess.run(['cc', '-std=gnu11', '-O1', '-g', '-Wall', '-Wextra', '-Werror', '-fsanitize=address,undefined',
                    '-fno-sanitize-recover=all', '-I' + str(ROOT / 'native'), str(p / 'check.c'), '-o', str(p / 'check')],
                   check=True)
    out = subprocess.run([str(p / 'check'), *paths], capture_output=True, text=True)
    if out.returncode:
        print(out.stdout, out.stderr)
        sys.exit('FAIL')
    print('PASS: IDs, param.sfo, request, tile record, command lines, next.txt, session marker, slots')

    # the builder's IDs (tools/home_link_ids.py) are the ones the console makes (the C driver pins the same string)
    sys.path.insert(0, str(ROOT / 'tools'))
    import home_link_ids
    assert home_link_ids.content_id(home_link_ids.tile_id(7)) == 'IV0000-ORBL00007_00-ORBISDESKLK00007'
    assert home_link_ids.tile_id(99999) == 'ORBL99999' and home_link_ids.valid('ORBL00001')
    assert not any(home_link_ids.valid(t) for t in ('ORBL00000', 'ORBW00002', 'ORBB00001', 'CUSA12345', None))
    for bad in (0, 100000):
        try:
            home_link_ids.tile_id(bad)
        except ValueError:
            pass
        else:
            sys.exit('FAIL: slot %d accepted' % bad)
    print('PASS: tools/home_link_ids.py matches native/home_link.h')
    # a non-Steam record's kind is told by the same bit Big Picture's NonSteamId sets (native/steam/steam_nonsteam.h)
    nonsteam_h = (ROOT / 'native/steam/steam_nonsteam.h').read_text()
    home_link_h = (ROOT / 'native/home_link.h').read_text()
    if 'return (id & 0x80000000u) != 0;' not in nonsteam_h or '#define HL_NON_STEAM_BIT 0x80000000UL' not in home_link_h:
        sys.exit('FAIL: IsNonSteamId and HL_NON_STEAM_BIT no longer name the same bit')
    print('PASS: HL_NON_STEAM_BIT is IsNonSteamId\'s bit')

    # a param.sfo PkgTool wrote for a real forwarder package (tools/build-home-forwarder.py), when one was built
    built = sorted((ROOT / 'build/home-forwarder').glob('ORBL?????/app/sce_sys/param.sfo'))
    if built:
        reader = p / 'reader.c'
        reader.write_text('#include "home_link.h"\nint main(int c,char**v){FILE*f=fopen(v[1],"rb");unsigned char b[16384];'
                          'size_t n=fread(b,1,sizeof(b),f);char id[10];fclose(f);(void)c;'
                          'if(!hl_sfo_title_id(b,n,id))return 1;puts(id);return 0;}\n')
        subprocess.run(['cc', '-std=gnu11', '-O1', '-Wall', '-Werror', '-fsanitize=address,undefined', '-I' + str(ROOT / 'native'),
                        str(reader), '-o', str(p / 'reader')], check=True)
        for path in built:
            got = subprocess.run([str(p / 'reader'), str(path)], capture_output=True, text=True)
            assert got.returncode == 0 and got.stdout.strip() == path.parents[2].name, (path, got.stdout, got.stderr)
        print('PASS: the title ID of %d built forwarder param.sfo files' % len(built))
    else:
        print('SKIP: no forwarder built in build/home-forwarder')
