/* SPDX-License-Identifier: LGPL-2.1-or-later */
/* A PS4 Home tile's picture on OrbisDesk's start screen (docs/HOME_TILES.md): started from a tile, the start screen
 * shows the game's picture where OrbisDesk's logo is (native/wine_hardware.c draw_screen). The picture is the
 * 512x512 icon0.png of the tile's package, which the manager keeps as HL_TILES/<tile>.png
 * (native/home_link_manager.c).
 *
 * Decoded with the OpenOrbis SDK's stb_image (include/stb/stb_image.h, pinned by hash in tools/build-wine-hardware.py),
 * PNG only. Compiled with -w into the home-link object, whose only globals are the pw_home_link_* calls. */
#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "home_link.h"

#define STB_IMAGE_IMPLEMENTATION
#define STB_IMAGE_STATIC
#define STBI_ONLY_PNG
#define STBI_NO_STDIO
#define STBI_NO_HDR
#define STBI_NO_LINEAR
#include <stb/stb_image.h>

#define HL_COVER_MAX (4u << 20)

/* the file at path, at most max bytes, into a new buffer; NULL when absent, empty or larger */
static unsigned char *read_all( const char *path, size_t max, size_t *size )
{
    unsigned char *data = malloc( max );
    size_t used = 0;
    ssize_t got = 1;
    int fd = open( path, O_RDONLY );
    if (fd < 0 || !data) { if (fd >= 0) close( fd ); free( data ); return NULL; }
    while (used < max && (got = read( fd, data + used, max - used )) > 0) used += (size_t)got;
    close( fd );
    if (got < 0 || !used || used >= max) { free( data ); return NULL; }
    *size = used;
    return data;
}

/* Where the game's art is in the picture: Big Picture's tile pictures carry it as a tEXt chunk "OrbisDesk-art" with
 * "x,y,w,h" (native/steam/steam_covers.cpp SquarePng); around it is a blurred fill for the PS4 Home tile. 1 with the
 * rectangle when the chunk is there and sane, 0 otherwise (the whole picture is the art). */
static int art_rect( const unsigned char *png, size_t size, int width, int height, int rect[4] )
{
    static const char keyword[] = "OrbisDesk-art";
    size_t at = 8;
    while (at + 12 <= size)
    {
        const unsigned long length = (unsigned long)png[at] << 24 | (unsigned long)png[at + 1] << 16 |
                                     (unsigned long)png[at + 2] << 8 | png[at + 3];
        const unsigned char *type = png + at + 4, *data = png + at + 8;
        char text[48];
        if (length > size - at - 12) return 0;
        if (!memcmp( type, "IDAT", 4 ) || !memcmp( type, "IEND", 4 )) return 0;   /* ancillary text comes before */
        if (!memcmp( type, "tEXt", 4 ) && length > sizeof(keyword) && length - sizeof(keyword) < sizeof(text) &&
            !memcmp( data, keyword, sizeof(keyword) ))
        {
            memcpy( text, data + sizeof(keyword), length - sizeof(keyword) );
            text[length - sizeof(keyword)] = 0;
            if (sscanf( text, "%d,%d,%d,%d", &rect[0], &rect[1], &rect[2], &rect[3] ) != 4) return 0;
            return rect[0] >= 0 && rect[1] >= 0 && rect[2] > 0 && rect[3] > 0 &&
                   rect[0] + rect[2] <= width && rect[1] + rect[3] <= height;
        }
        at += 12 + length;
    }
    return 0;
}

/* tile's kept picture as side x side opaque 0xffRRGGBB pixels in out (the box average of the source), for a
 * tile ID; 0 with why when there is none or it does not decode. Outside the art (art_rect) it is black, as the
 * start screen's background: the blurred sides belong to the PS4 Home tile only. */
int pw_home_link_cover( const char *tile, uint32_t *out, int side, char *why, size_t why_size );
int pw_home_link_cover( const char *tile, uint32_t *out, int side, char *why, size_t why_size )
{
    char path[128];
    unsigned char *file, *rgba;
    size_t size = 0;
    int width = 0, height = 0, channels = 0, art[4];

    if (!tile || !hl_tile_id_valid( tile ) || !out || side <= 0)
    {
        snprintf( why, why_size, "bad arguments" );
        return 0;
    }
    snprintf( path, sizeof(path), HL_TILES "/%s.png", tile );
    if (!(file = read_all( path, HL_COVER_MAX, &size )))
    {
        snprintf( why, why_size, "no picture kept" );
        return 0;
    }
    rgba = stbi_load_from_memory( file, (int)size, &width, &height, &channels, 4 );
    if (!rgba || width <= 0 || height <= 0)
    {
        free( file );
        snprintf( why, why_size, "not a PNG (%s)", stbi_failure_reason() ? stbi_failure_reason() : "-" );
        stbi_image_free( rgba );
        return 0;
    }
    if (!art_rect( file, size, width, height, art )) art[0] = art[1] = 0, art[2] = width, art[3] = height;
    free( file );
    for (int y = 0; y < side; y++)
    {
        int y0 = y * height / side, y1 = (y + 1) * height / side;
        if (y1 <= y0) y1 = y0 + 1;
        for (int x = 0; x < side; x++)
        {
            int x0 = x * width / side, x1 = (x + 1) * width / side;
            unsigned long r = 0, g = 0, b = 0, n = 0;
            if (x1 <= x0) x1 = x0 + 1;
            /* the blurred fill around the art: black, as the start screen's background */
            if (x0 < art[0] || x1 > art[0] + art[2] || y0 < art[1] || y1 > art[1] + art[3])
            {
                out[y * side + x] = 0xff000000u;
                continue;
            }
            for (int sy = y0; sy < y1; sy++)
                for (int sx = x0; sx < x1; sx++)
                {
                    const unsigned char *p = rgba + ((size_t)sy * (size_t)width + (size_t)sx) * 4;
                    /* over black, as the start screen's background */
                    r += p[0] * p[3] / 255u;
                    g += p[1] * p[3] / 255u;
                    b += p[2] * p[3] / 255u;
                    n++;
                }
            out[y * side + x] = 0xff000000u | (uint32_t)(r / n) << 16 | (uint32_t)(g / n) << 8 | (uint32_t)(b / n);
        }
    }
    stbi_image_free( rgba );
    why[0] = 0;
    return 1;
}
