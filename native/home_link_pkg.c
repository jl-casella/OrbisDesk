/* SPDX-License-Identifier: LGPL-3.0-or-later */
/* A PS4 Home tile's package, made on the console (home_link_pkg.h, docs/HOME_TILES.md).
 *
 * Derived from LibOrbisPkg (maxton, LGPL-3.0), commit 643477263b2644e0803e0f58b8726ea4e3f3b7d4,
 * https://github.com/maxton/LibOrbisPkg. Ported files: PKG/PkgBuilder.cs, PKG/Pkg.cs, PKG/Entry.cs,
 * PKG/PkgWriter.cs and PKG/Enums.cs (header, entries, digests, signature); PFS/PFSBuilder.cs,
 * PFS/PfsProperties.cs, PFS/PfsStructs.cs, PFS/FSTree.cs, PFS/FlatPathTable.cs and PFS/PFSCWriter.cs (the inner
 * and outer file systems); PlayGo/ChunkDat.cs and PlayGo/Manifest.cs; SFO/ParamSfo.cs; Rif/LicenseDat.cs and
 * Rif/LicenseInfo.cs; Util/Crypto.cs, Util/MersenneTwister.cs and Util/XtsBlockTransform.cs; and from
 * Util/Keys.cs the published fake and debug keys this case uses.
 *
 * Only what a Home tile needs: volume type pkg_ps4_app (content type GD, with the PlayGo entries), files stored
 * uncompressed as a gp4 has them by default, one image. SHA-256 (FIPS 180-4), HMAC (RFC 2104), AES-128
 * (FIPS 197) with CBC and XTS, and the 2048-bit modular exponentiation are written here from those standards. */
#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "home_link_pkg.h"

#define BLOCK 0x10000               /* PFS block and PlayGo chunk */
#define DINODE_D32 0xA8             /* unsigned 32-bit inode (inner image) */
#define DINODE_S32 0x2C8            /* signed 32-bit inode (outer image) */
#define SIG 36                      /* a block's signature: HMAC-SHA256 and the block number */
#define SIGS_PER_BLOCK (BLOCK / SIG)
#define BODY_OFFSET 0x2000
#define CONTENT_TYPE_GD 0x1A
#define DRM_PS4 0xF

/* ------------------------------------------------------------------------------------------------------------
 * Keys (Util/Keys.cs): the fake image key's modulus, the debug license's key, the package public keys
 * (PkgPublicKeys; [3] also signs the header) and the keystone's HMAC keys. All published with LibOrbisPkg. */

static const unsigned char fake_modulus[256] =
{
    0xc6, 0xcf, 0x71, 0xe7, 0xe5, 0x9a, 0xf0, 0xd1, 0x2a, 0x2c, 0x45, 0x8b, 0xf9, 0x2a, 0x0e, 0xc1,
    0x43, 0x05, 0x8b, 0xc3, 0x71, 0x17, 0x80, 0x1d, 0xcd, 0x49, 0x7d, 0xde, 0x35, 0x9d, 0x25, 0x9b,
    0xa0, 0xd7, 0xa0, 0xf2, 0x7d, 0x6c, 0x08, 0x7e, 0xaa, 0x55, 0x02, 0x68, 0x2b, 0x23, 0xc6, 0x44,
    0xb8, 0x44, 0x18, 0xeb, 0x56, 0xcf, 0x16, 0xa2, 0x48, 0x03, 0xc9, 0xe7, 0x4f, 0x87, 0xeb, 0x3d,
    0x30, 0xc3, 0x15, 0x88, 0xbf, 0x20, 0xe7, 0x9d, 0xff, 0x77, 0x0c, 0xde, 0x1d, 0x24, 0x1e, 0x63,
    0xa9, 0x4f, 0x8a, 0xbf, 0x5b, 0xbe, 0x60, 0x19, 0x68, 0x33, 0x3b, 0xfc, 0xed, 0x9f, 0x47, 0x4e,
    0x5f, 0xf8, 0xea, 0xcb, 0x3d, 0x00, 0xbd, 0x67, 0x01, 0xf9, 0x2c, 0x6d, 0xc6, 0xac, 0x13, 0x64,
    0xe7, 0x67, 0x14, 0xf3, 0xdc, 0x52, 0x69, 0x6a, 0xb9, 0x83, 0x2c, 0x42, 0x30, 0x13, 0x1b, 0xb2,
    0xd8, 0xa5, 0x02, 0x0d, 0x79, 0xed, 0x96, 0xb1, 0x0d, 0xf8, 0xcc, 0x0c, 0xdf, 0x81, 0x95, 0x4f,
    0x03, 0x58, 0x09, 0x57, 0x0e, 0x80, 0x69, 0x2e, 0xfe, 0xff, 0x52, 0x77, 0xea, 0x75, 0x28, 0xa8,
    0xfb, 0xc9, 0xbe, 0xbf, 0x9f, 0xbb, 0xb7, 0x79, 0x8e, 0x18, 0x05, 0xe1, 0x80, 0xbd, 0x50, 0x34,
    0x94, 0x81, 0xd3, 0x53, 0xc2, 0x69, 0xa2, 0xd2, 0x4c, 0xcf, 0x6c, 0xf4, 0x57, 0x2c, 0x10, 0x4a,
    0x3f, 0xfb, 0x22, 0xfd, 0x8b, 0x97, 0xe2, 0xc9, 0x5b, 0xa6, 0x2b, 0xcd, 0xd6, 0x1b, 0x6b, 0xdb,
    0x68, 0x7f, 0x4b, 0xc2, 0xa0, 0x50, 0x34, 0xc0, 0x05, 0xe5, 0x8d, 0xef, 0x24, 0x67, 0xff, 0x93,
    0x40, 0xcf, 0x2d, 0x62, 0xa2, 0xa0, 0x50, 0xb1, 0xf1, 0x3a, 0xa8, 0x3d, 0xfd, 0x80, 0xd1, 0xf9,
    0xb8, 0x05, 0x22, 0xaf, 0xc8, 0x35, 0x45, 0x90, 0x58, 0x8e, 0xe3, 0x3a, 0x7c, 0xbd, 0x3e, 0x27,
};

static const unsigned char rif_modulus[256] =
{
    0xc2, 0xd2, 0x44, 0xbc, 0xdd, 0x84, 0x3f, 0xd9, 0xc5, 0x22, 0xaf, 0xf7, 0xfc, 0x88, 0x8a, 0x33,
    0x80, 0xed, 0x8e, 0xe2, 0xcc, 0x81, 0xf7, 0xec, 0xf8, 0x1c, 0x79, 0xbf, 0x02, 0xbb, 0x12, 0x8e,
    0x61, 0x68, 0x29, 0x1b, 0x15, 0xb6, 0x5e, 0xc6, 0xf8, 0xbf, 0x5a, 0xe0, 0x3b, 0x6a, 0x6c, 0xd9,
    0xd6, 0xf5, 0x75, 0xab, 0xa0, 0x6f, 0x34, 0x81, 0x34, 0x9a, 0x5b, 0xad, 0xed, 0x31, 0xe3, 0xc6,
    0xea, 0x1a, 0xd1, 0x13, 0x22, 0xbb, 0xb3, 0xda, 0xb3, 0xb2, 0x53, 0xbd, 0x45, 0x79, 0x87, 0xad,
    0x0a, 0x01, 0x72, 0x18, 0x10, 0x29, 0x49, 0xf4, 0x41, 0x7f, 0xd6, 0x47, 0x0c, 0x72, 0x92, 0x9e,
    0xe9, 0xbb, 0x95, 0xa9, 0x5d, 0x79, 0xeb, 0xe4, 0x30, 0x76, 0x90, 0x45, 0x4b, 0x9d, 0x9c, 0xcf,
    0x92, 0x03, 0x60, 0x8c, 0x4b, 0x6c, 0xb3, 0x7a, 0x3a, 0x05, 0x39, 0xa0, 0x66, 0xa9, 0x35, 0xcf,
    0xb9, 0xfa, 0xad, 0x9c, 0xab, 0xeb, 0xe4, 0x6a, 0x8c, 0xe9, 0x3b, 0xcc, 0x72, 0x12, 0x62, 0x63,
    0xbd, 0x80, 0xc4, 0xee, 0x37, 0x2b, 0x32, 0x03, 0xa3, 0x09, 0xf7, 0xa0, 0x61, 0x57, 0xad, 0x0d,
    0xcf, 0x15, 0x98, 0x9e, 0x4e, 0x49, 0xf8, 0xb5, 0xa3, 0x5c, 0x27, 0xee, 0x45, 0x04, 0xea, 0xe4,
    0x4b, 0xbc, 0x8f, 0x87, 0xed, 0x19, 0x1e, 0x46, 0x75, 0x63, 0xc4, 0x5b, 0xd5, 0xbc, 0x09, 0x2f,
    0x02, 0x73, 0x19, 0x3c, 0x58, 0x55, 0x49, 0x66, 0x4c, 0x11, 0xec, 0x0f, 0x09, 0xfa, 0xa5, 0x56,
    0x0a, 0x5a, 0x63, 0x56, 0xad, 0xa0, 0x0d, 0x86, 0x08, 0xc1, 0xe6, 0xb6, 0x13, 0x22, 0x49, 0x2f,
    0x7c, 0xdb, 0x4c, 0x56, 0x97, 0x0e, 0xc2, 0xd9, 0x2e, 0x87, 0xbc, 0x0e, 0x67, 0xc0, 0x1b, 0x58,
    0xbc, 0x64, 0x2b, 0xc2, 0x6e, 0xe2, 0x93, 0x2e, 0xb5, 0x6b, 0x70, 0xa4, 0x42, 0x9f, 0x64, 0xc1,
};

static const unsigned char rif_private_exponent[256] =
{
    0x01, 0x61, 0xad, 0xd8, 0x9c, 0x06, 0x89, 0xd0, 0x60, 0xc8, 0x41, 0xf0, 0xb3, 0x83, 0x01, 0x5d,
    0xe3, 0xa2, 0x6b, 0xa2, 0xba, 0x9a, 0x0a, 0x58, 0xcd, 0x1a, 0xa0, 0x97, 0x64, 0xec, 0xd0, 0x31,
    0x1f, 0xca, 0x36, 0x0e, 0x69, 0xdd, 0x40, 0xf7, 0x4e, 0xc0, 0xc6, 0xa3, 0x73, 0xf0, 0x69, 0x84,
    0xb2, 0xf4, 0x4b, 0x29, 0x14, 0x2a, 0x6d, 0xb8, 0x23, 0xd8, 0x1b, 0x61, 0xd4, 0x9e, 0x87, 0xb3,
    0xbb, 0xa9, 0xc4, 0x85, 0x4a, 0xf8, 0x03, 0x4a, 0xbf, 0xfe, 0xf9, 0xfe, 0x8b, 0xdd, 0x54, 0x83,
    0xba, 0xe0, 0x2f, 0x3f, 0xb1, 0xef, 0xa5, 0x05, 0x5d, 0x28, 0x8b, 0xab, 0xb5, 0xd0, 0x23, 0x2f,
    0x8a, 0xcf, 0x48, 0x7c, 0xaa, 0xbb, 0xc8, 0x5b, 0x36, 0x27, 0xc5, 0x16, 0xa4, 0xb6, 0x61, 0xac,
    0x0c, 0x28, 0x47, 0x79, 0x3f, 0x38, 0xae, 0x5e, 0x25, 0xc6, 0xaf, 0x35, 0xae, 0xbc, 0xb0, 0xf3,
    0xbc, 0xbd, 0xfd, 0xa4, 0x87, 0x0d, 0x14, 0x3d, 0x90, 0xe4, 0xde, 0x5d, 0x1d, 0x46, 0x81, 0xf1,
    0x28, 0x6d, 0x2f, 0x2c, 0x5e, 0x97, 0x2d, 0x89, 0x2a, 0x51, 0x72, 0x3c, 0x20, 0x02, 0x59, 0xb1,
    0x98, 0x93, 0x05, 0x1e, 0x3f, 0xa1, 0x8a, 0x69, 0x30, 0x0e, 0x70, 0x84, 0x8b, 0xae, 0x97, 0xa1,
    0x08, 0x95, 0x63, 0x4c, 0xc7, 0xe8, 0x5d, 0x59, 0xca, 0x78, 0x2a, 0x23, 0x87, 0xac, 0x6f, 0x04,
    0x33, 0xb1, 0x61, 0xb9, 0xf0, 0x95, 0xda, 0x33, 0xcc, 0xe0, 0x4c, 0x82, 0x68, 0x82, 0x14, 0x51,
    0xbe, 0x49, 0x1c, 0x58, 0xa2, 0x8b, 0x05, 0x4e, 0x98, 0x37, 0xeb, 0x94, 0x0b, 0x01, 0x22, 0xdc,
    0xb3, 0x19, 0xca, 0x77, 0xa6, 0x6e, 0x97, 0xff, 0x8a, 0x53, 0x5a, 0xc5, 0x24, 0xe4, 0xaf, 0x6e,
    0xa8, 0x2b, 0x53, 0xa4, 0xbe, 0x96, 0xa5, 0x7b, 0xce, 0x22, 0x56, 0xa3, 0xf1, 0xcf, 0x14, 0xa5,
};

static const unsigned char rif_debug_key[16] =
{
    0x96, 0xc2, 0x26, 0x8d, 0x69, 0x26, 0x1c, 0x8b, 0x1e, 0x3b, 0x6b, 0xff, 0x2f, 0xe0, 0x4e, 0x12,
};

static const unsigned char keystone_hmac_key[32] =
{
    0xc7, 0x44, 0x05, 0xf6, 0x74, 0x24, 0xba, 0x34, 0x2b, 0xc1, 0x27, 0x62, 0x51, 0xbb, 0xc2, 0xf5,
    0x55, 0xf1, 0x60, 0x25, 0xb6, 0xa1, 0xb6, 0x71, 0x47, 0x80, 0xdb, 0xae, 0xc8, 0x52, 0xfa, 0x2f,
};

static const unsigned char keystone_mac_data[32] =
{
    0x78, 0x3d, 0x6f, 0x3a, 0xe9, 0x1c, 0x0e, 0x07, 0x12, 0xfc, 0xaa, 0xb7, 0x95, 0x0b, 0xde, 0x06,
    0x85, 0x5c, 0xf7, 0xa2, 0x2d, 0xcd, 0xbd, 0xe1, 0x27, 0xe9, 0xbf, 0xcb, 0xad, 0x0f, 0xf0, 0xfe,
};

static const unsigned char pkg_public_keys[7][256] =
{
    {
        0xd6, 0xaa, 0x0c, 0x5c, 0x0d, 0x6d, 0xc9, 0xe5, 0xee, 0x28, 0xf9, 0xaa, 0x8d, 0xbc, 0x72, 0x36,
        0x69, 0x96, 0x17, 0xb6, 0x5f, 0x8a, 0x4d, 0x96, 0x9c, 0x88, 0x41, 0x33, 0x0c, 0xb3, 0xfb, 0xa0,
        0xd6, 0x33, 0x2d, 0x20, 0x2f, 0xe3, 0x0d, 0xad, 0xe0, 0x7a, 0x3e, 0x4a, 0x28, 0x2f, 0x76, 0x29,
        0x1b, 0x4f, 0x8a, 0x34, 0x74, 0x36, 0xc8, 0xc9, 0x40, 0x46, 0x4d, 0xb2, 0xbe, 0xed, 0xcb, 0x72,
        0x3e, 0x81, 0xff, 0xa3, 0xac, 0x52, 0xa2, 0x45, 0x13, 0xc7, 0x81, 0xb2, 0x21, 0x5c, 0xbe, 0x97,
        0x9d, 0x07, 0x0e, 0x8f, 0xc8, 0x46, 0xe9, 0xbb, 0xa6, 0xa5, 0x6e, 0xd4, 0x48, 0x87, 0xbb, 0xe6,
        0xf6, 0x0c, 0x48, 0x66, 0x50, 0x10, 0x9a, 0xab, 0x0f, 0x36, 0xb0, 0x1f, 0x28, 0xe0, 0x56, 0xe4,
        0x08, 0xd3, 0x76, 0x62, 0x9f, 0x07, 0x03, 0x26, 0x36, 0x76, 0xb5, 0x8e, 0xb3, 0x73, 0x92, 0x66,
        0x58, 0x57, 0x94, 0x3a, 0xcf, 0xbc, 0x21, 0x2b, 0xa0, 0x08, 0xba, 0x2c, 0x37, 0x81, 0x18, 0xf7,
        0xd8, 0x1e, 0xa9, 0x1a, 0x45, 0x68, 0x95, 0xbf, 0x16, 0x86, 0x17, 0x35, 0x30, 0x9a, 0x79, 0xbf,
        0xa9, 0xdb, 0x96, 0xc2, 0x1f, 0x0d, 0x9f, 0xfc, 0x8b, 0x3b, 0x4f, 0x81, 0xea, 0xad, 0x87, 0xf6,
        0x73, 0x0f, 0x70, 0x9a, 0x29, 0x18, 0x39, 0x8e, 0x9c, 0x36, 0x9a, 0x23, 0xbc, 0x94, 0x06, 0x9b,
        0x1b, 0x7b, 0x34, 0xa1, 0x8b, 0x5f, 0x06, 0xc4, 0x79, 0x65, 0xe9, 0x65, 0xb3, 0xfb, 0xf6, 0x13,
        0x2f, 0xb7, 0xc0, 0xb5, 0x4e, 0x48, 0x8e, 0xb6, 0x61, 0xa9, 0x95, 0xd8, 0x3e, 0x7f, 0x57, 0xe0,
        0x7b, 0x4e, 0x21, 0x25, 0x09, 0x6f, 0x5f, 0x47, 0x4d, 0x33, 0x3c, 0x06, 0x34, 0xae, 0x85, 0xe8,
        0x9d, 0x48, 0x06, 0xbd, 0xd1, 0xee, 0x0c, 0x9c, 0xef, 0x63, 0x41, 0x4c, 0x26, 0xfd, 0xc8, 0x8f,
    },
    {
        0xb9, 0x69, 0x53, 0xee, 0xa5, 0x4b, 0x1e, 0xb2, 0xf7, 0x15, 0xea, 0xb6, 0x21, 0x72, 0xbc, 0xec,
        0x4d, 0x8f, 0xd3, 0x9d, 0x48, 0x36, 0x09, 0xd4, 0xf6, 0x32, 0x04, 0x3a, 0xab, 0x20, 0x57, 0xd9,
        0x51, 0x0f, 0xed, 0x35, 0x7a, 0xf9, 0x86, 0x3c, 0xc8, 0xcf, 0x65, 0x24, 0x27, 0xdc, 0x86, 0xb2,
        0x81, 0x6c, 0x48, 0x0d, 0x5f, 0x30, 0xcb, 0x16, 0xc7, 0x33, 0xb4, 0x3e, 0xd3, 0x8c, 0xc1, 0x9c,
        0xe2, 0x1a, 0xd6, 0x82, 0xc1, 0xed, 0x92, 0x26, 0xa2, 0x40, 0x8b, 0xd4, 0xc0, 0x80, 0x7f, 0x9f,
        0xbd, 0xa6, 0x4b, 0x94, 0x20, 0x92, 0xf7, 0xf4, 0x2d, 0xcb, 0x88, 0xe5, 0x13, 0x5f, 0x92, 0xd2,
        0xb1, 0xb9, 0x09, 0x79, 0x95, 0xab, 0x0e, 0x42, 0xe3, 0xca, 0x36, 0x91, 0x15, 0x9d, 0xed, 0xa9,
        0x3a, 0xc1, 0xb0, 0xa2, 0x18, 0xd7, 0x1e, 0x12, 0x8a, 0xd2, 0xdb, 0x11, 0x4f, 0xbd, 0xe5, 0x32,
        0x8b, 0x61, 0x37, 0x53, 0xea, 0x4a, 0x4a, 0xe6, 0xfd, 0xf9, 0x4b, 0x4d, 0x8e, 0xde, 0x12, 0x0e,
        0xbf, 0x41, 0x4e, 0x3c, 0x76, 0xe0, 0xc9, 0x39, 0x8c, 0xd9, 0x2d, 0xb8, 0xa5, 0xf4, 0x88, 0x33,
        0xf3, 0x36, 0x4f, 0xa9, 0x8b, 0xbb, 0x92, 0x89, 0xec, 0xb2, 0xa8, 0xde, 0x9f, 0xd9, 0xcf, 0xed,
        0xa7, 0x4e, 0x55, 0x76, 0x9b, 0xed, 0x39, 0xc5, 0xe1, 0xab, 0x0c, 0x5d, 0x89, 0x07, 0x5e, 0x2b,
        0x33, 0x9c, 0x6d, 0xa7, 0x48, 0xaa, 0x2c, 0x57, 0x99, 0xa7, 0xd4, 0x8a, 0xff, 0x91, 0x0a, 0x55,
        0x4a, 0xaf, 0x34, 0x4a, 0x07, 0xcc, 0xed, 0x8c, 0x1d, 0xe4, 0x5c, 0x54, 0xd6, 0xb4, 0xbd, 0xda,
        0x59, 0x95, 0xf1, 0x6e, 0x64, 0xc6, 0xda, 0x01, 0x65, 0x56, 0x25, 0x47, 0x79, 0x85, 0x5e, 0x4c,
        0x97, 0x68, 0xe7, 0xfd, 0xdf, 0xd7, 0xd7, 0xdf, 0x56, 0xbd, 0x17, 0x3f, 0xa5, 0xdd, 0xce, 0xdd,
    },
    {
        0x9d, 0x2a, 0x60, 0xa2, 0x53, 0x8f, 0xa2, 0x18, 0xd1, 0xa6, 0x36, 0xde, 0x7c, 0xce, 0x7a, 0xf8,
        0x95, 0x0b, 0x72, 0x6b, 0x52, 0x75, 0x3a, 0x24, 0x19, 0xa4, 0x54, 0x5c, 0xa7, 0x5e, 0xcc, 0xb3,
        0x43, 0xab, 0xae, 0x83, 0x84, 0xca, 0x0b, 0x7f, 0xfd, 0x26, 0x9d, 0x7e, 0x4d, 0x36, 0x9d, 0x05,
        0x47, 0xaa, 0xda, 0x16, 0xf3, 0x3a, 0x56, 0xeb, 0x9e, 0x37, 0x65, 0x7c, 0xfc, 0xd9, 0x3e, 0xde,
        0xe6, 0x2b, 0xab, 0x09, 0x78, 0xf1, 0x5d, 0x99, 0xdd, 0x57, 0xba, 0x5b, 0x17, 0xa6, 0x50, 0x55,
        0xd5, 0x93, 0x92, 0x30, 0xd7, 0x7a, 0x3b, 0xd4, 0x7c, 0x5d, 0xbd, 0x1e, 0x78, 0xd6, 0xd2, 0xc7,
        0xc1, 0x84, 0xd3, 0xbd, 0x4e, 0x7f, 0xb8, 0x92, 0x7d, 0xb6, 0xe6, 0xec, 0x61, 0xd8, 0x17, 0x96,
        0xbd, 0x31, 0xfb, 0xdb, 0xb6, 0xac, 0x58, 0xdf, 0x69, 0x43, 0xc8, 0xa8, 0xca, 0xcf, 0x03, 0x08,
        0xf4, 0x6f, 0x28, 0xb8, 0xff, 0x97, 0x5a, 0x7d, 0x73, 0x31, 0xdb, 0xb3, 0x62, 0xd4, 0x07, 0x36,
        0x40, 0x3c, 0x5d, 0x65, 0x97, 0xa5, 0x4f, 0xd1, 0xda, 0xd9, 0x15, 0x34, 0xbe, 0x98, 0xc8, 0x0a,
        0x33, 0x74, 0x14, 0x13, 0x81, 0x4c, 0x51, 0xd0, 0xee, 0xe4, 0xfa, 0x56, 0x60, 0xc4, 0x2f, 0x7c,
        0xa6, 0xa9, 0xdd, 0x0a, 0x11, 0x10, 0xbd, 0xf4, 0x98, 0xb1, 0xf1, 0xc9, 0xf8, 0x1e, 0x74, 0x31,
        0xbd, 0xd6, 0xce, 0x91, 0xd0, 0xab, 0xdb, 0x1e, 0xc9, 0x3f, 0x03, 0x40, 0x94, 0x7a, 0x6e, 0x6b,
        0xf0, 0x4c, 0x78, 0xdf, 0x46, 0x31, 0x63, 0xc3, 0xb3, 0x20, 0x8d, 0xa2, 0x39, 0x35, 0x4e, 0x6a,
        0xd9, 0xa7, 0x8d, 0x9f, 0xce, 0x9d, 0xa4, 0x60, 0x42, 0x13, 0x77, 0x91, 0x52, 0x4d, 0x45, 0xbf,
        0xc8, 0x46, 0x96, 0xb8, 0x7c, 0x0a, 0x7b, 0x2c, 0xfa, 0xdf, 0x39, 0x43, 0xce, 0x86, 0xdd, 0xe9,
    },
    {
        0xd2, 0x12, 0xfc, 0x33, 0x5f, 0x6d, 0xdb, 0x83, 0x16, 0x09, 0x62, 0x8b, 0x03, 0x56, 0x27, 0x37,
        0x82, 0xd4, 0x77, 0x85, 0x35, 0x29, 0x39, 0x2d, 0x52, 0x6b, 0x8c, 0x4c, 0x8c, 0xfb, 0x06, 0xc1,
        0x84, 0x5b, 0xe7, 0xd4, 0xf7, 0xbc, 0xd2, 0x4e, 0x62, 0x45, 0xcd, 0x2a, 0xbb, 0xd7, 0x77, 0x76,
        0x45, 0x36, 0x55, 0x27, 0x3f, 0xb3, 0xf5, 0xf9, 0x8e, 0xda, 0x4b, 0xef, 0xaa, 0x59, 0xae, 0xb3,
        0x9b, 0xea, 0x54, 0x98, 0xd2, 0x06, 0x32, 0x6a, 0x58, 0x31, 0x2a, 0xe0, 0xd4, 0x4f, 0x90, 0xb5,
        0x0a, 0x7d, 0xec, 0xf4, 0x3a, 0x9c, 0x52, 0x67, 0x2d, 0x99, 0x31, 0x8e, 0x0c, 0x43, 0xe6, 0x82,
        0xfe, 0x07, 0x46, 0xe1, 0x2e, 0x50, 0xd4, 0x1f, 0x2d, 0x2f, 0x7e, 0xd9, 0x08, 0xba, 0x06, 0xb3,
        0xbf, 0x2e, 0x20, 0x3f, 0x4e, 0x3f, 0xfe, 0x44, 0xff, 0xaa, 0x50, 0x43, 0x57, 0x91, 0x69, 0x94,
        0x49, 0x15, 0x82, 0x82, 0xe4, 0x0f, 0x4c, 0x8d, 0x9d, 0x2c, 0xc9, 0x5b, 0x1d, 0x64, 0xbf, 0x88,
        0x8b, 0xd4, 0xc5, 0x94, 0xe7, 0x65, 0x47, 0x84, 0x1e, 0xe5, 0x79, 0x10, 0xfb, 0x98, 0x93, 0x47,
        0xb9, 0x7d, 0x85, 0x12, 0xa6, 0x40, 0x98, 0x2c, 0xf7, 0x92, 0xbc, 0x95, 0x19, 0x32, 0xed, 0xe8,
        0x90, 0x56, 0x0d, 0x65, 0xc1, 0xaa, 0x78, 0xc6, 0x2e, 0x54, 0xfd, 0x5f, 0x54, 0xa1, 0xf6, 0x7e,
        0xe5, 0xe0, 0x5f, 0x61, 0xc1, 0x20, 0xb4, 0xb9, 0xb4, 0x33, 0x08, 0x70, 0xe4, 0xdf, 0x89, 0x56,
        0xed, 0x01, 0x29, 0x46, 0x77, 0x5f, 0x8c, 0xb8, 0xa9, 0xf5, 0x1e, 0x2e, 0xb3, 0xb9, 0xbf, 0xe0,
        0x09, 0xb7, 0x8d, 0x28, 0xd4, 0xa6, 0xc3, 0xb8, 0x1e, 0x1f, 0x07, 0xeb, 0xb4, 0x12, 0x0b, 0x95,
        0xb8, 0x85, 0x30, 0xfd, 0xdc, 0x39, 0x13, 0xd0, 0x7c, 0xdc, 0x8f, 0xed, 0xf9, 0xc9, 0xa3, 0xc1,
    },
    {
        0xc9, 0xb2, 0x40, 0x2b, 0x79, 0x55, 0x6a, 0xf9, 0x60, 0x5e, 0x09, 0x86, 0x44, 0xe8, 0x65, 0x57,
        0x9f, 0x3d, 0xf6, 0xf4, 0x80, 0x0d, 0x23, 0x0c, 0xd5, 0xee, 0x4b, 0xc1, 0x8d, 0x5a, 0x78, 0x2a,
        0x94, 0x22, 0x4f, 0xd9, 0x95, 0x9d, 0x86, 0x3d, 0x48, 0xb3, 0xb9, 0x7c, 0x6f, 0xb8, 0x93, 0x9f,
        0xff, 0xcc, 0xc3, 0x90, 0x19, 0xa4, 0x64, 0x95, 0x9e, 0x6b, 0xda, 0x17, 0x24, 0x0b, 0xe0, 0xac,
        0xf6, 0xb2, 0xbb, 0xbe, 0x1c, 0xcc, 0xa2, 0xe3, 0x77, 0xfb, 0x41, 0x0c, 0xdc, 0xe3, 0x38, 0x9e,
        0x86, 0xa2, 0x6f, 0xe5, 0xa6, 0x7d, 0x96, 0x94, 0xbe, 0xff, 0xc7, 0x6f, 0xce, 0x4c, 0x82, 0x9b,
        0x67, 0x91, 0x08, 0xb2, 0xc3, 0xb4, 0x72, 0xf4, 0xad, 0x2f, 0x4c, 0x4c, 0xa3, 0xf4, 0xc9, 0x71,
        0x2e, 0x3a, 0xcc, 0x1e, 0x50, 0xd1, 0x99, 0x41, 0xc5, 0x50, 0x97, 0xb4, 0x10, 0x04, 0xe8, 0xab,
        0x4e, 0x2b, 0x89, 0x7c, 0xa8, 0xe1, 0xbf, 0xea, 0x7f, 0xac, 0x3c, 0x15, 0xe5, 0xb2, 0x39, 0x4c,
        0x44, 0x9d, 0x82, 0x36, 0x74, 0xbf, 0x0a, 0x84, 0x23, 0x2b, 0xca, 0xbf, 0x01, 0x19, 0x3f, 0x52,
        0x06, 0xfb, 0x5a, 0xac, 0x28, 0xc6, 0x8f, 0xbf, 0x70, 0x05, 0x70, 0x33, 0xb4, 0xe6, 0xcc, 0x85,
        0x4e, 0x54, 0xcd, 0x18, 0x1c, 0x38, 0x00, 0x58, 0x05, 0x61, 0x92, 0xc9, 0x45, 0xa9, 0x72, 0xf0,
        0x69, 0x00, 0x89, 0xbc, 0xb2, 0x34, 0x2b, 0x79, 0xf6, 0x8f, 0x53, 0x6e, 0x80, 0x50, 0xc3, 0x83,
        0x88, 0xe7, 0x36, 0x83, 0x8c, 0x7d, 0xdf, 0x67, 0x43, 0x3f, 0x56, 0x78, 0x52, 0x7c, 0x09, 0xab,
        0xac, 0x80, 0xc5, 0x84, 0x98, 0x71, 0x61, 0x16, 0xd7, 0x8c, 0x05, 0xe0, 0x03, 0xe1, 0xcc, 0xba,
        0xa7, 0xa7, 0x41, 0x6d, 0x35, 0x48, 0x7c, 0xa0, 0x6d, 0x5b, 0x9e, 0xc2, 0xd2, 0x43, 0x95, 0xc7,
    },
    {
        0xe3, 0x56, 0xf1, 0x6b, 0x5d, 0xff, 0x3c, 0x7d, 0xff, 0x42, 0xe7, 0x9a, 0x32, 0xc1, 0x44, 0xe8,
        0x3b, 0xde, 0x58, 0xdf, 0x19, 0xbb, 0x9c, 0x4a, 0x0f, 0x5a, 0xff, 0x15, 0x39, 0x02, 0xde, 0x76,
        0x65, 0xbf, 0x2a, 0x71, 0x62, 0xee, 0x0d, 0x34, 0xa2, 0x8d, 0x73, 0x71, 0x83, 0x93, 0xea, 0x05,
        0x91, 0x23, 0x17, 0x43, 0xc8, 0x06, 0x38, 0x1a, 0x95, 0xe5, 0x80, 0x6a, 0xd0, 0xac, 0xdd, 0x8c,
        0x91, 0xfb, 0x1f, 0xd7, 0xa2, 0x1a, 0x69, 0x3d, 0x03, 0x7c, 0xdd, 0x8e, 0x2d, 0xb0, 0xb2, 0x4c,
        0xc4, 0xab, 0x73, 0xce, 0x65, 0xa1, 0xa3, 0xe6, 0x53, 0x63, 0x41, 0x92, 0x0b, 0x6e, 0x08, 0x77,
        0x77, 0x2b, 0x97, 0x62, 0xc8, 0x01, 0xdf, 0x3c, 0x4b, 0x9a, 0x39, 0x2c, 0xd2, 0xab, 0xde, 0x7d,
        0x27, 0xe7, 0xa7, 0x6a, 0x99, 0x7d, 0xa3, 0x9e, 0x6e, 0x5a, 0x2b, 0xaf, 0x17, 0x23, 0x74, 0xf0,
        0xe6, 0xf7, 0xd0, 0x7e, 0x1a, 0xf7, 0x39, 0x4b, 0xb7, 0x9d, 0xba, 0x81, 0x3a, 0xf6, 0x75, 0x7e,
        0x02, 0x0a, 0x1b, 0x86, 0xf7, 0x04, 0x65, 0xb7, 0x57, 0x1d, 0x50, 0xc9, 0x82, 0x34, 0x8f, 0x54,
        0x61, 0x0c, 0x0a, 0x4b, 0xb8, 0x47, 0x9f, 0xfc, 0xac, 0xc4, 0x0f, 0x18, 0xbc, 0x3e, 0x80, 0xbd,
        0xdf, 0xa9, 0x2d, 0xc8, 0x8c, 0x89, 0xa7, 0xdf, 0x55, 0x66, 0xc2, 0xb0, 0xee, 0x5a, 0x23, 0x86,
        0x00, 0xea, 0xa4, 0x85, 0x19, 0x30, 0xec, 0xe8, 0x6c, 0x0b, 0x30, 0x2e, 0x3e, 0x6b, 0xaa, 0xc8,
        0xd0, 0x18, 0x5a, 0xc0, 0x49, 0x00, 0x2b, 0x3a, 0xbc, 0x75, 0x4c, 0xd3, 0x58, 0x6a, 0x76, 0x42,
        0x4f, 0xc4, 0x5a, 0xb1, 0xd1, 0xd7, 0x27, 0x11, 0xfd, 0x5b, 0x4c, 0xb7, 0x93, 0x70, 0x82, 0x99,
        0xde, 0x23, 0xf2, 0xc3, 0xde, 0x09, 0x6c, 0x2b, 0xa7, 0xf2, 0x64, 0xbf, 0x95, 0x48, 0x9c, 0xd1,
    },
    {
        0xe9, 0xca, 0xc3, 0x44, 0xb4, 0xd9, 0x6a, 0x2c, 0x5c, 0x25, 0x5d, 0xf0, 0xf1, 0x84, 0x8c, 0x80,
        0x0d, 0x55, 0xf8, 0x7e, 0x26, 0x32, 0x6c, 0x3b, 0x0c, 0x1a, 0x14, 0x46, 0x2d, 0x5f, 0xd0, 0x57,
        0xd4, 0xa0, 0xb8, 0x7c, 0x8b, 0xb6, 0x88, 0x0b, 0xa9, 0xd3, 0xac, 0x28, 0x2c, 0x38, 0xc0, 0x6d,
        0x0a, 0x30, 0xfe, 0x80, 0xd7, 0x1a, 0xb4, 0x81, 0xd6, 0xa1, 0x76, 0x22, 0x19, 0x8d, 0xb0, 0x4c,
        0xc3, 0x0f, 0x23, 0x38, 0x2b, 0x1b, 0xa1, 0x2b, 0x1b, 0xcb, 0x7e, 0xe0, 0xc5, 0xfc, 0x79, 0x96,
        0x0a, 0x53, 0x7a, 0x11, 0xb3, 0x23, 0x04, 0x71, 0xe6, 0x3f, 0x2c, 0xae, 0xed, 0xd5, 0x49, 0xb3,
        0x25, 0x5f, 0xda, 0x80, 0x7a, 0xf1, 0xaf, 0x91, 0xdb, 0x17, 0x70, 0xa5, 0x22, 0x1c, 0x5c, 0xaf,
        0xe6, 0x06, 0xcd, 0xe2, 0x11, 0x8f, 0x68, 0x42, 0xe7, 0x94, 0x2d, 0x8f, 0x25, 0xd2, 0x3c, 0xc4,
        0xaf, 0x98, 0x67, 0x9f, 0xcf, 0x16, 0xbe, 0x70, 0x1e, 0x79, 0xb8, 0xc8, 0x1f, 0x70, 0x46, 0x49,
        0x39, 0x06, 0xa1, 0xff, 0x9e, 0x01, 0x1e, 0xc0, 0xcf, 0x1d, 0xc8, 0x04, 0x80, 0x61, 0xc2, 0x2c,
        0x78, 0x69, 0xb2, 0x3b, 0x4d, 0xa2, 0x0f, 0xdb, 0xb7, 0x64, 0xb4, 0x65, 0xba, 0xae, 0x2f, 0xc6,
        0x9b, 0x09, 0xfb, 0x6e, 0x49, 0x7c, 0xe1, 0xa0, 0x18, 0x2d, 0x66, 0x62, 0xab, 0xde, 0xc3, 0xc9,
        0x60, 0xfa, 0x67, 0xf3, 0x50, 0x55, 0x26, 0xae, 0x0f, 0xb5, 0xe0, 0xcd, 0xd3, 0xd9, 0xb6, 0x73,
        0xe2, 0x99, 0xa6, 0xe1, 0xba, 0xdd, 0x47, 0x8d, 0x54, 0x65, 0x12, 0xeb, 0xe9, 0x24, 0xff, 0x26,
        0xc2, 0xb8, 0xaf, 0x07, 0x92, 0x1a, 0x3b, 0x12, 0x31, 0x71, 0x13, 0x03, 0x63, 0xd0, 0xa6, 0x31,
        0x4d, 0x55, 0x95, 0x99, 0x21, 0x4c, 0xec, 0x48, 0xfd, 0x09, 0xe0, 0x75, 0x85, 0x46, 0x5b, 0x85,
    },
};

/* ------------------------------------------------------------------------------------------------------------
 * Bytes */

static void put_le16( unsigned char *p, uint32_t v ) { p[0] = (unsigned char)v; p[1] = (unsigned char)(v >> 8); }
static void put_le32( unsigned char *p, uint32_t v ) { put_le16( p, v & 0xffff ); put_le16( p + 2, v >> 16 ); }
static void put_le64( unsigned char *p, uint64_t v ) { put_le32( p, (uint32_t)v ); put_le32( p + 4, (uint32_t)(v >> 32) ); }
static void put_be16( unsigned char *p, uint32_t v ) { p[0] = (unsigned char)(v >> 8); p[1] = (unsigned char)v; }
static void put_be32( unsigned char *p, uint32_t v ) { put_be16( p, v >> 16 ); put_be16( p + 2, v & 0xffff ); }
static void put_be64( unsigned char *p, uint64_t v ) { put_be32( p, (uint32_t)(v >> 32) ); put_be32( p + 4, (uint32_t)v ); }
static uint32_t get_be32( const unsigned char *p ) { return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3]; }
static uint64_t align_up( uint64_t value, uint64_t to ) { return (value + to - 1) / to * to; }
static uint64_t ceil_div( uint64_t a, uint64_t b ) { return (a + b - 1) / b; }

/* ------------------------------------------------------------------------------------------------------------
 * SHA-256 and HMAC-SHA256 */

struct sha256
{
    uint32_t h[8];
    uint64_t bytes;
    unsigned char block[64];
    size_t used;
};

static const uint32_t sha_k[64] =
{
    0x428a2f98, 0x71374491, 0xb5c0fbcf, 0xe9b5dba5, 0x3956c25b, 0x59f111f1, 0x923f82a4, 0xab1c5ed5,
    0xd807aa98, 0x12835b01, 0x243185be, 0x550c7dc3, 0x72be5d74, 0x80deb1fe, 0x9bdc06a7, 0xc19bf174,
    0xe49b69c1, 0xefbe4786, 0x0fc19dc6, 0x240ca1cc, 0x2de92c6f, 0x4a7484aa, 0x5cb0a9dc, 0x76f988da,
    0x983e5152, 0xa831c66d, 0xb00327c8, 0xbf597fc7, 0xc6e00bf3, 0xd5a79147, 0x06ca6351, 0x14292967,
    0x27b70a85, 0x2e1b2138, 0x4d2c6dfc, 0x53380d13, 0x650a7354, 0x766a0abb, 0x81c2c92e, 0x92722c85,
    0xa2bfe8a1, 0xa81a664b, 0xc24b8b70, 0xc76c51a3, 0xd192e819, 0xd6990624, 0xf40e3585, 0x106aa070,
    0x19a4c116, 0x1e376c08, 0x2748774c, 0x34b0bcb5, 0x391c0cb3, 0x4ed8aa4a, 0x5b9cca4f, 0x682e6ff3,
    0x748f82ee, 0x78a5636f, 0x84c87814, 0x8cc70208, 0x90befffa, 0xa4506ceb, 0xbef9a3f7, 0xc67178f2,
};

static uint32_t ror( uint32_t x, int n ) { return x >> n | x << (32 - n); }

static void sha256_block( uint32_t *h, const unsigned char *p )
{
    uint32_t w[64], a = h[0], b = h[1], c = h[2], d = h[3], e = h[4], f = h[5], g = h[6], k = h[7];
    for (int i = 0; i < 16; i++) w[i] = get_be32( p + 4 * i );
    for (int i = 16; i < 64; i++)
        w[i] = w[i - 16] + (ror( w[i - 15], 7 ) ^ ror( w[i - 15], 18 ) ^ w[i - 15] >> 3) + w[i - 7]
               + (ror( w[i - 2], 17 ) ^ ror( w[i - 2], 19 ) ^ w[i - 2] >> 10);
    for (int i = 0; i < 64; i++)
    {
        uint32_t t1 = k + (ror( e, 6 ) ^ ror( e, 11 ) ^ ror( e, 25 )) + ((e & f) ^ (~e & g)) + sha_k[i] + w[i];
        uint32_t t2 = (ror( a, 2 ) ^ ror( a, 13 ) ^ ror( a, 22 )) + ((a & b) ^ (a & c) ^ (b & c));
        k = g; g = f; f = e; e = d + t1; d = c; c = b; b = a; a = t1 + t2;
    }
    h[0] += a; h[1] += b; h[2] += c; h[3] += d; h[4] += e; h[5] += f; h[6] += g; h[7] += k;
}

static void sha256_init( struct sha256 *s )
{
    static const uint32_t start[8] = { 0x6a09e667, 0xbb67ae85, 0x3c6ef372, 0xa54ff53a, 0x510e527f, 0x9b05688c, 0x1f83d9ab, 0x5be0cd19 };
    memcpy( s->h, start, sizeof(start) );
    s->bytes = 0;
    s->used = 0;
}

static void sha256_update( struct sha256 *s, const void *data, size_t size )
{
    const unsigned char *p = data;
    s->bytes += size;
    if (s->used)
    {
        size_t take = 64 - s->used < size ? 64 - s->used : size;
        memcpy( s->block + s->used, p, take );
        s->used += take; p += take; size -= take;
        if (s->used < 64) return;
        sha256_block( s->h, s->block );
        s->used = 0;
    }
    for (; size >= 64; p += 64, size -= 64) sha256_block( s->h, p );
    memcpy( s->block, p, size );
    s->used = size;
}

static void sha256_final( struct sha256 *s, unsigned char out[32] )
{
    unsigned char tail[72] = { 0x80 };
    size_t pad = (s->used < 56 ? 56 : 120) - s->used;
    put_be64( tail + pad, s->bytes * 8 );
    sha256_update( s, tail, pad + 8 );
    for (int i = 0; i < 8; i++) put_be32( out + 4 * i, s->h[i] );
}

static void sha256( const void *data, size_t size, unsigned char out[32] )
{
    struct sha256 s;
    sha256_init( &s );
    sha256_update( &s, data, size );
    sha256_final( &s, out );
}

static void hmac_sha256( const unsigned char *key, size_t key_size, const void *data, size_t size, unsigned char out[32] )
{
    unsigned char k[64] = { 0 }, pad[64], inner[32];
    struct sha256 s;
    if (key_size > 64) sha256( key, key_size, k );
    else memcpy( k, key, key_size );
    for (int i = 0; i < 64; i++) pad[i] = k[i] ^ 0x36;
    sha256_init( &s );
    sha256_update( &s, pad, 64 );
    sha256_update( &s, data, size );
    sha256_final( &s, inner );
    for (int i = 0; i < 64; i++) pad[i] = k[i] ^ 0x5c;
    sha256_init( &s );
    sha256_update( &s, pad, 64 );
    sha256_update( &s, inner, 32 );
    sha256_final( &s, out );
}

/* ------------------------------------------------------------------------------------------------------------
 * AES-128 (encryption only), CBC, and XTS as Util/XtsBlockTransform.cs */

static const unsigned char aes_sbox[256] =
{
    0x63, 0x7c, 0x77, 0x7b, 0xf2, 0x6b, 0x6f, 0xc5, 0x30, 0x01, 0x67, 0x2b, 0xfe, 0xd7, 0xab, 0x76,
    0xca, 0x82, 0xc9, 0x7d, 0xfa, 0x59, 0x47, 0xf0, 0xad, 0xd4, 0xa2, 0xaf, 0x9c, 0xa4, 0x72, 0xc0,
    0xb7, 0xfd, 0x93, 0x26, 0x36, 0x3f, 0xf7, 0xcc, 0x34, 0xa5, 0xe5, 0xf1, 0x71, 0xd8, 0x31, 0x15,
    0x04, 0xc7, 0x23, 0xc3, 0x18, 0x96, 0x05, 0x9a, 0x07, 0x12, 0x80, 0xe2, 0xeb, 0x27, 0xb2, 0x75,
    0x09, 0x83, 0x2c, 0x1a, 0x1b, 0x6e, 0x5a, 0xa0, 0x52, 0x3b, 0xd6, 0xb3, 0x29, 0xe3, 0x2f, 0x84,
    0x53, 0xd1, 0x00, 0xed, 0x20, 0xfc, 0xb1, 0x5b, 0x6a, 0xcb, 0xbe, 0x39, 0x4a, 0x4c, 0x58, 0xcf,
    0xd0, 0xef, 0xaa, 0xfb, 0x43, 0x4d, 0x33, 0x85, 0x45, 0xf9, 0x02, 0x7f, 0x50, 0x3c, 0x9f, 0xa8,
    0x51, 0xa3, 0x40, 0x8f, 0x92, 0x9d, 0x38, 0xf5, 0xbc, 0xb6, 0xda, 0x21, 0x10, 0xff, 0xf3, 0xd2,
    0xcd, 0x0c, 0x13, 0xec, 0x5f, 0x97, 0x44, 0x17, 0xc4, 0xa7, 0x7e, 0x3d, 0x64, 0x5d, 0x19, 0x73,
    0x60, 0x81, 0x4f, 0xdc, 0x22, 0x2a, 0x90, 0x88, 0x46, 0xee, 0xb8, 0x14, 0xde, 0x5e, 0x0b, 0xdb,
    0xe0, 0x32, 0x3a, 0x0a, 0x49, 0x06, 0x24, 0x5c, 0xc2, 0xd3, 0xac, 0x62, 0x91, 0x95, 0xe4, 0x79,
    0xe7, 0xc8, 0x37, 0x6d, 0x8d, 0xd5, 0x4e, 0xa9, 0x6c, 0x56, 0xf4, 0xea, 0x65, 0x7a, 0xae, 0x08,
    0xba, 0x78, 0x25, 0x2e, 0x1c, 0xa6, 0xb4, 0xc6, 0xe8, 0xdd, 0x74, 0x1f, 0x4b, 0xbd, 0x8b, 0x8a,
    0x70, 0x3e, 0xb5, 0x66, 0x48, 0x03, 0xf6, 0x0e, 0x61, 0x35, 0x57, 0xb9, 0x86, 0xc1, 0x1d, 0x9e,
    0xe1, 0xf8, 0x98, 0x11, 0x69, 0xd9, 0x8e, 0x94, 0x9b, 0x1e, 0x87, 0xe9, 0xce, 0x55, 0x28, 0xdf,
    0x8c, 0xa1, 0x89, 0x0d, 0xbf, 0xe6, 0x42, 0x68, 0x41, 0x99, 0x2d, 0x0f, 0xb0, 0x54, 0xbb, 0x16,
};

struct aes { unsigned char round_key[176]; };

static void aes_init( struct aes *a, const unsigned char key[16] )
{
    unsigned char rcon = 1;
    memcpy( a->round_key, key, 16 );
    for (int i = 16; i < 176; i += 4)
    {
        unsigned char t[4];
        memcpy( t, a->round_key + i - 4, 4 );
        if (i % 16 == 0)
        {
            unsigned char first = t[0];
            t[0] = aes_sbox[t[1]] ^ rcon; t[1] = aes_sbox[t[2]]; t[2] = aes_sbox[t[3]]; t[3] = aes_sbox[first];
            rcon = (unsigned char)(rcon << 1 ^ (rcon & 0x80 ? 0x1b : 0));
        }
        for (int j = 0; j < 4; j++) a->round_key[i + j] = a->round_key[i - 16 + j] ^ t[j];
    }
}

static unsigned char xtime( unsigned char x ) { return (unsigned char)(x << 1 ^ (x & 0x80 ? 0x1b : 0)); }

static void aes_encrypt( const struct aes *a, unsigned char b[16] )
{
    unsigned char s[16];
    for (int i = 0; i < 16; i++) s[i] = b[i] ^ a->round_key[i];
    for (int round = 1; round <= 10; round++)
    {
        unsigned char t[16];
        /* SubBytes and ShiftRows: column c, row r takes the byte of column c + r */
        for (int c = 0; c < 4; c++)
            for (int r = 0; r < 4; r++) t[4 * c + r] = aes_sbox[s[4 * ((c + r) & 3) + r]];
        if (round < 10)
            for (int c = 0; c < 4; c++)
            {
                unsigned char *col = t + 4 * c, all = col[0] ^ col[1] ^ col[2] ^ col[3], first = col[0];
                col[0] ^= all ^ xtime( col[0] ^ col[1] );
                col[1] ^= all ^ xtime( col[1] ^ col[2] );
                col[2] ^= all ^ xtime( col[2] ^ col[3] );
                col[3] ^= all ^ xtime( col[3] ^ first );
            }
        for (int i = 0; i < 16; i++) s[i] = t[i] ^ a->round_key[16 * round + i];
    }
    memcpy( b, s, 16 );
}

/* Crypto.AesCbcCfb128Encrypt: CBC without padding (every caller's size is a multiple of 16) */
static void aes_cbc_encrypt( unsigned char *data, size_t size, const unsigned char key[16], const unsigned char iv[16] )
{
    struct aes a;
    const unsigned char *chain = iv;
    aes_init( &a, key );
    for (size_t at = 0; at + 16 <= size; at += 16)
    {
        for (int i = 0; i < 16; i++) data[at + i] ^= chain[i];
        aes_encrypt( &a, data + at );
        chain = data + at;
    }
}

/* XtsBlockTransform.EncryptSector: the tweak is the sector number, little-endian */
static void xts_encrypt_sector( const struct aes *data_key, const struct aes *tweak_key, unsigned char *sector,
                                size_t size, uint64_t number )
{
    unsigned char tweak[16] = { 0 };
    put_le64( tweak, number );
    aes_encrypt( tweak_key, tweak );
    for (size_t at = 0; at < size; at += 16)
    {
        unsigned char carry = 0;
        for (int i = 0; i < 16; i++) sector[at + i] ^= tweak[i];
        aes_encrypt( data_key, sector + at );
        for (int i = 0; i < 16; i++) sector[at + i] ^= tweak[i];
        for (int i = 0; i < 16; i++)
        {
            unsigned char top = tweak[i] >> 7;
            tweak[i] = (unsigned char)(tweak[i] << 1 | carry);
            carry = top;
        }
        if (carry) tweak[0] ^= 0x87;
    }
}

/* ------------------------------------------------------------------------------------------------------------
 * MT19937 (Util/MersenneTwister.cs), seeded by an array */

struct mt { uint32_t s[624]; unsigned next; };

static void mt_seed( struct mt *m, const uint32_t *key, unsigned length )
{
    unsigned i = 1, j = 0;
    m->s[0] = 0x12BD6AA;
    for (unsigned k = 1; k < 624; k++) m->s[k] = k + 0x6C078965u * (m->s[k - 1] ^ m->s[k - 1] >> 30);
    for (unsigned k = length > 624 ? length : 624; k > 0; k--)
    {
        m->s[i] = (m->s[i] ^ (m->s[i - 1] ^ m->s[i - 1] >> 30) * 0x19660Du) + key[j] + j;
        i++; j++;
        if (i >= 624) { m->s[0] = m->s[623]; i = 1; }
        if (j >= length) j = 0;
    }
    for (unsigned k = 0; k < 623; k++)
    {
        m->s[i] = (m->s[i] ^ (m->s[i - 1] ^ m->s[i - 1] >> 30) * 0x5D588B65u) - i;
        i++;
        if (i >= 624) { m->s[0] = m->s[623]; i = 1; }
    }
    m->s[0] = 0x80000000u;
    m->next = 624;
}

static uint32_t mt_next( struct mt *m )
{
    uint32_t y;
    if (m->next >= 624)
    {
        for (unsigned k = 0; k < 624; k++)
        {
            y = (m->s[k] & 0x80000000u) | (m->s[(k + 1) % 624] & 0x7fffffffu);
            m->s[k] = m->s[(k + 397) % 624] ^ y >> 1 ^ (y & 1 ? 0x9908b0dfu : 0);
        }
        m->next = 0;
    }
    y = m->s[m->next++];
    y ^= y >> 11;
    y ^= y << 7 & 0x9d2c5680u;
    y ^= y << 15 & 0xefc60000u;
    y ^= y >> 18;
    return y;
}

/* ------------------------------------------------------------------------------------------------------------
 * RSA-2048: Montgomery modular exponentiation over 32-bit limbs, least significant first */

#define LIMBS 64

struct mont { uint32_t n[LIMBS], rr[LIMBS], n0; };

static void bn_from_be( uint32_t *x, const unsigned char *b )
{
    for (int i = 0; i < LIMBS; i++) x[i] = get_be32( b + 4 * (LIMBS - 1 - i) );
}

static int bn_less( const uint32_t *a, const uint32_t *b )
{
    for (int i = LIMBS - 1; i >= 0; i--)
        if (a[i] != b[i]) return a[i] < b[i];
    return 0;
}

static void bn_sub( uint32_t *a, const uint32_t *b )
{
    uint64_t borrow = 0;
    for (int i = 0; i < LIMBS; i++)
    {
        uint64_t d = (uint64_t)a[i] - b[i] - borrow;
        a[i] = (uint32_t)d;
        borrow = d >> 63;
    }
}

static void mont_mul( uint32_t *r, const uint32_t *a, const uint32_t *b, const struct mont *m )
{
    uint32_t t[LIMBS + 2] = { 0 };
    for (int i = 0; i < LIMBS; i++)
    {
        uint64_t c = 0, x;
        uint32_t q;
        for (int j = 0; j < LIMBS; j++)
        {
            c += (uint64_t)t[j] + (uint64_t)a[j] * b[i];
            t[j] = (uint32_t)c;
            c >>= 32;
        }
        x = (uint64_t)t[LIMBS] + c;
        t[LIMBS] = (uint32_t)x;
        t[LIMBS + 1] = (uint32_t)(x >> 32);
        q = t[0] * m->n0;
        c = ((uint64_t)t[0] + (uint64_t)q * m->n[0]) >> 32;
        for (int j = 1; j < LIMBS; j++)
        {
            c += (uint64_t)t[j] + (uint64_t)q * m->n[j];
            t[j - 1] = (uint32_t)c;
            c >>= 32;
        }
        x = (uint64_t)t[LIMBS] + c;
        t[LIMBS - 1] = (uint32_t)x;
        t[LIMBS] = t[LIMBS + 1] + (uint32_t)(x >> 32);
    }
    if (t[LIMBS] || !bn_less( t, m->n )) bn_sub( t, m->n );
    memcpy( r, t, LIMBS * sizeof(uint32_t) );
}

static void mont_init( struct mont *m, const unsigned char modulus[256] )
{
    uint32_t inverse = 1;
    bn_from_be( m->n, modulus );
    for (int i = 0; i < 5; i++) inverse *= 2 - m->n[0] * inverse;     /* Newton: n[0] * inverse = 1 mod 2^32 */
    m->n0 = 0 - inverse;
    /* rr = 2^4096 mod n, by doubling */
    memset( m->rr, 0, sizeof(m->rr) );
    m->rr[0] = 1;
    for (int k = 0; k < 2 * LIMBS * 32; k++)
    {
        uint32_t carry = m->rr[LIMBS - 1] >> 31;
        for (int i = LIMBS - 1; i > 0; i--) m->rr[i] = m->rr[i] << 1 | m->rr[i - 1] >> 31;
        m->rr[0] <<= 1;
        if (carry || !bn_less( m->rr, m->n )) bn_sub( m->rr, m->n );
    }
}

/* out = in ^ exponent mod modulus; all big-endian (Crypto.RSA2048Encrypt) */
static void rsa_modexp( unsigned char out[256], const unsigned char in[256], const unsigned char *exponent,
                        size_t exponent_size, const unsigned char modulus[256] )
{
    struct mont m;
    uint32_t base[LIMBS], acc[LIMBS], one[LIMBS] = { 1 };
    mont_init( &m, modulus );
    bn_from_be( base, in );
    mont_mul( base, base, m.rr, &m );
    mont_mul( acc, one, m.rr, &m );
    for (size_t i = 0; i < exponent_size; i++)
        for (int bit = 7; bit >= 0; bit--)
        {
            mont_mul( acc, acc, acc, &m );
            if (exponent[i] >> bit & 1) mont_mul( acc, acc, base, &m );
        }
    mont_mul( acc, acc, one, &m );
    for (int i = 0; i < LIMBS; i++) put_be32( out + 4 * (LIMBS - 1 - i), acc[i] );
}

/* Crypto.RSA2048EncryptKey: PKCS#1 type 2 padding from a Mersenne Twister seeded with the key and the input,
 * then the public exponent 65537. Reproducible, and needs no private key. */
static void rsa_encrypt_key( unsigned char out[256], const unsigned char modulus[256], const unsigned char hash[32] )
{
    static const unsigned char e65537[3] = { 1, 0, 1 };
    unsigned char buffer[256 + 32], digest[32], padded[256] = { 0 }, source[48];
    uint32_t seed[8];
    struct mt m;
    memcpy( buffer, modulus, 256 );
    memcpy( buffer + 256, hash, 32 );
    sha256( buffer, sizeof(buffer), digest );
    sha256( digest, 32, digest );
    for (int i = 0; i < 8; i++) seed[i] = get_be32( digest + 4 * i );
    mt_seed( &m, seed, 8 );
    padded[1] = 2;
    memcpy( padded + 224, hash, 32 );
    for (int k = 2; k < 223;)
    {
        for (int i = 0; i < 12; i++) put_be32( source + 4 * i, mt_next( &m ) );
        sha256( source, sizeof(source), digest );
        for (int i = 0; i < 32 && k < 223; i++)
            if (digest[i]) padded[k++] = digest[i];
    }
    rsa_modexp( out, padded, e65537, sizeof(e65537), modulus );
}

/* Crypto.RSA2048SignSha256: a PKCS#1 v1.5 SHA-256 signature with the debug license key */
static void rsa_sign_rif( unsigned char out[256], const unsigned char hash[32] )
{
    static const unsigned char digest_info[19] =
        { 0x30, 0x31, 0x30, 0x0d, 0x06, 0x09, 0x60, 0x86, 0x48, 0x01, 0x65, 0x03, 0x04, 0x02, 0x01, 0x05, 0x00, 0x04, 0x20 };
    unsigned char block[256];
    block[0] = 0;
    block[1] = 1;
    memset( block + 2, 0xff, 256 - 3 - 19 - 32 );
    block[256 - 19 - 32 - 1] = 0;
    memcpy( block + 256 - 19 - 32, digest_info, 19 );
    memcpy( block + 256 - 32, hash, 32 );
    rsa_modexp( out, block, rif_private_exponent, sizeof(rif_private_exponent), rif_modulus );
}

/* ------------------------------------------------------------------------------------------------------------
 * Errors, checks and small helpers */

struct job
{
    const struct hlp_params *params;
    const char *passcode;
    char *why;
    size_t why_size;
};

static int fail( struct job *j, const char *message, const char *detail )
{
    if (j->why && j->why_size)
        snprintf( j->why, j->why_size, detail ? "%s: %s" : "%s", message, detail );
    return -1;
}

static int ascii_ok( const char *s, size_t length )
{
    if (!s || strlen( s ) != length) return 0;
    for (size_t i = 0; i < length; i++)
        if (s[i] < 0x20 || s[i] > 0x7e) return 0;
    return 1;
}

/* UTF-8 without control characters, overlong forms or surrogates */
static int utf8_ok( const char *text )
{
    const unsigned char *p = (const unsigned char *)text;
    size_t n = strlen( text );
    for (size_t i = 0; i < n;)
    {
        unsigned c = p[i], more, code;
        if (c < 0x80)
        {
            if (c < 0x20 || c == 0x7f) return 0;
            i++;
            continue;
        }
        if (c >= 0xc2 && c <= 0xdf) more = 1, code = c & 0x1f;
        else if (c >= 0xe0 && c <= 0xef) more = 2, code = c & 0x0f;
        else if (c >= 0xf0 && c <= 0xf4) more = 3, code = c & 0x07;
        else return 0;
        for (unsigned k = 1; k <= more; k++)
        {
            if (i + k >= n || (p[i + k] & 0xc0) != 0x80) return 0;
            code = code << 6 | (p[i + k] & 0x3f);
        }
        if ((more == 2 && (code < 0x800 || (code >= 0xd800 && code <= 0xdfff))) || (more == 3 && (code < 0x10000 || code > 0x10ffff)))
            return 0;
        if (code < 0xa0) return 0;      /* C1 controls */
        i += more + 1;
    }
    return 1;
}

/* a package path: relative, parts of letters, digits, '.', '_' and '-', not "." or ".." */
static int path_ok( const char *path )
{
    size_t part = 0;
    if (!path || !*path || strlen( path ) > 255) return 0;
    for (const char *p = path;; p++)
    {
        if (*p == '/' || !*p)
        {
            if (!part || (part == 1 && p[-1] == '.') || (part == 2 && p[-1] == '.' && p[-2] == '.')) return 0;
            if (!*p) return 1;
            part = 0;
            continue;
        }
        if (!((*p >= 'a' && *p <= 'z') || (*p >= 'A' && *p <= 'Z') || (*p >= '0' && *p <= '9') || *p == '.' || *p == '_' || *p == '-'))
            return 0;
        part++;
    }
}

static int lower_equal( const char *a, const char *b )
{
    for (; *a && *b; a++, b++)
    {
        char x = *a >= 'A' && *a <= 'Z' ? *a + 32 : *a, y = *b >= 'A' && *b <= 'Z' ? *b + 32 : *b;
        if (x != y) return 0;
    }
    return *a == *b;
}

/* .NET's default string order (the culture's), which LibOrbisPkg sorts paths with: case is ignored first, and
 * punctuation comes before digits and letters ('_' '-' '.' '/'); then lower case before upper case. */
static int collation_weight( unsigned char c )
{
    switch (c)
    {
    case '_': return 1;
    case '-': return 2;
    case '.': return 3;
    case '/': return 4;
    }
    if (c >= '0' && c <= '9') return 10 + (c - '0');
    if (c >= 'a' && c <= 'z') return 20 + (c - 'a');
    if (c >= 'A' && c <= 'Z') return 20 + (c - 'A');
    return 0;
}

static int path_order( const char *a, const char *b )
{
    size_t i;
    for (i = 0; a[i] && b[i]; i++)
    {
        int d = collation_weight( (unsigned char)a[i] ) - collation_weight( (unsigned char)b[i] );
        if (d) return d;
    }
    if (a[i] || b[i]) return a[i] ? 1 : -1;
    for (i = 0; a[i]; i++)
        if (a[i] != b[i]) return a[i] >= 'a' && a[i] <= 'z' ? -1 : 1;
    return 0;
}

/* ------------------------------------------------------------------------------------------------------------
 * Package entries a file of sce_sys can be (PKG/Enums.cs EntryNames), and the names the builder makes itself */

static uint32_t sce_sys_entry( const char *name )
{
    static const struct { const char *name; uint32_t id; } fixed[] =
    {
        { "nptitle.dat", 0x402 }, { "npbind.dat", 0x403 }, { "pronunciation.xml", 0x1004 },
        { "pronunciation.sig", 0x1005 }, { "pic1.png", 0x1006 }, { "shareparam.json", 0x100B },
        { "shareoverlayimage.png", 0x100C }, { "save_data.png", 0x100D }, { "shareprivacyguardimage.png", 0x100E },
        { "icon0.png", 0x1200 }, { "pic0.png", 0x1220 }, { "snd0.at9", 0x1240 }, { "icon0.dds", 0x1280 },
        { "pic0.dds", 0x12A0 }, { "pic1.dds", 0x12C0 },
    };
    static const struct { const char *prefix, *suffix; uint32_t first; } numbered[] =
    {
        { "icon0_", ".png", 0x1201 }, { "icon0_", ".dds", 0x1281 }, { "pic1_", ".png", 0x1241 }, { "pic1_", ".dds", 0x12C1 },
    };
    for (size_t i = 0; i < sizeof(fixed) / sizeof(fixed[0]); i++)
        if (!strcmp( name, fixed[i].name )) return fixed[i].id;
    for (size_t i = 0; i < sizeof(numbered) / sizeof(numbered[0]); i++)
    {
        size_t p = strlen( numbered[i].prefix );
        if (strncmp( name, numbered[i].prefix, p ) || name[p] < '0' || name[p] > '9' || name[p + 1] < '0' || name[p + 1] > '9'
            || strcmp( name + p + 2, numbered[i].suffix ))
            continue;
        if ((name[p] - '0') * 10 + (name[p + 1] - '0') <= 30) return numbered[i].first + (uint32_t)((name[p] - '0') * 10 + (name[p + 1] - '0'));
    }
    return 0;
}

static int sce_sys_reserved( const char *name )
{
    static const char *const reserved[] =
    {
        "param.sfo", "keystone", "license.dat", "license.info", "selfinfo.dat", "imageinfo.dat", "target-deltainfo.dat",
        "origin-deltainfo.dat", "psreserved.dat", "playgo-chunk.dat", "playgo-chunk.sha", "playgo-manifest.xml",
        "pubtoolinfo.dat", ".digests", ".entry_keys", ".image_key", ".general_digests", ".metas", ".entry_names",
    };
    for (size_t i = 0; i < sizeof(reserved) / sizeof(reserved[0]); i++)
        if (!strcmp( name, reserved[i] )) return 1;
    return 0;
}

/* ------------------------------------------------------------------------------------------------------------
 * Keys of the package (Crypto.ComputeKeys, Crypto.CreateKeystone) */

static void compute_key( const struct job *j, uint32_t index, unsigned char out[32] )
{
    unsigned char data[96], number[4], id[48] = { 0 };
    put_be32( number, index );
    sha256( number, 4, data );
    memcpy( id, j->params->content_id, 36 );
    sha256( id, 48, data + 32 );
    memcpy( data + 64, j->passcode, 32 );
    sha256( data, 96, out );
}

static void make_keystone( const char *passcode, unsigned char out[96] )
{
    static const unsigned char head[32] = { 'k', 'e', 'y', 's', 't', 'o', 'n', 'e', 2, 0, 1, 0 };
    memcpy( out, head, 32 );
    hmac_sha256( keystone_hmac_key, 32, passcode, 32, out + 32 );
    hmac_sha256( keystone_mac_data, 32, out, 64, out + 64 );
}

/* ------------------------------------------------------------------------------------------------------------
 * PFS images (PFS/PFSBuilder.cs). The inner image holds the files; the outer one holds the inner one, as
 * pfs_image.dat behind a PFSC header, and is signed and encrypted. */

struct pfs;

struct pfs_node
{
    char *path;                     /* "/sce_sys/about"; the root's is "" */
    const char *name;               /* the last part of path */
    size_t parent;                  /* the root is its own parent */
    int dir;
    const unsigned char *data;      /* a file's contents */
    uint64_t size;                  /* a file's size; a folder's dirents */
    uint64_t size_compressed;
    struct pfs *nested;             /* the outer image's pfs_image.dat */
    uint64_t pfsc_header;
    size_t ino;
};

struct pfs_inode
{
    uint32_t mode, nlink, flags, blocks;
    uint64_t size, size_compressed;
    int64_t db[12];
};

struct pfs_sig { uint64_t block, offset, size; };

struct pfs
{
    int sign;                       /* the outer image */
    uint64_t time, min_blocks;
    unsigned char seed[16], ekpfs[32];
    struct pfs_node *node;          /* node[0] is uroot; files in the order the gp4 lists them */
    size_t nodes, node_cap;
    size_t *dirs, dir_count;        /* folders by path (not the root) */
    size_t *files, file_count;      /* files by path */
    size_t *layout, layout_count;   /* uroot, folders, then files as FSDir.GetAllChildrenFiles lists them */
    struct pfs_inode *inode;        /* 0 super root, 1 flat_path_table, 2 uroot, then folders and files */
    size_t inodes;
    struct pfs_inode table;         /* the superblock's inode of the inode blocks */
    uint64_t ndblock, inode_blocks, empty_block;
    uint32_t *fpt;                  /* flat_path_table: (hash, inode) pairs by hash */
    size_t fpt_count;
    struct pfs_sig *data_sig, *final_sig;
    size_t data_sigs, final_sigs, sig_cap;
};

#define MODE_RX 0x16D
#define MODE_DIR 0x4000
#define MODE_FILE 0x8000
#define FLAG_COMPRESSED 0x1
#define FLAG_SIGNED 0xC             /* unk2 | unk3 of a signed inode */
#define FLAG_READONLY 0x10
#define FLAG_INTERNAL 0x20000

static void pfs_free( struct pfs *p )
{
    for (size_t i = 0; i < p->nodes; i++) free( p->node[i].path );
    free( p->node );
    free( p->dirs );
    free( p->files );
    free( p->layout );
    free( p->inode );
    free( p->fpt );
    free( p->data_sig );
    free( p->final_sig );
    memset( p, 0, sizeof(*p) );
}

static size_t pfs_find( const struct pfs *p, const char *path )
{
    for (size_t i = 0; i < p->nodes; i++)
        if (!strcmp( p->node[i].path, path )) return i;
    return (size_t)-1;
}

/* adds a node under parent, path being the parent's path, '/' and name */
static size_t pfs_add( struct pfs *p, size_t parent, const char *name, size_t name_size, int dir )
{
    struct pfs_node *n;
    size_t base = parent == (size_t)-1 ? 0 : strlen( p->node[parent].path );
    if (p->nodes == p->node_cap)
    {
        size_t cap = p->node_cap ? 2 * p->node_cap : 32;
        struct pfs_node *grown = realloc( p->node, cap * sizeof(*grown) );
        if (!grown) return (size_t)-1;
        p->node = grown;
        p->node_cap = cap;
    }
    n = &p->node[p->nodes];
    memset( n, 0, sizeof(*n) );
    if (!(n->path = malloc( base + name_size + 2 ))) return (size_t)-1;
    if (parent == (size_t)-1) n->path[0] = 0;
    else
    {
        memcpy( n->path, p->node[parent].path, base );
        n->path[base] = '/';
        memcpy( n->path + base + 1, name, name_size );
        n->path[base + 1 + name_size] = 0;
    }
    n->name = parent == (size_t)-1 ? n->path : n->path + base + 1;
    n->parent = parent == (size_t)-1 ? p->nodes : parent;
    n->dir = dir;
    return p->nodes++;
}

/* the folder of a package path ("a/b/c" makes "/a" and "/a/b"); returns the last one, or -1 */
static size_t pfs_folders( struct pfs *p, const char *path, int whole )
{
    size_t at = 0;
    const char *end = whole ? path + strlen( path ) : strrchr( path, '/' );
    if (!end) return 0;
    for (const char *s = path; s <= end;)
    {
        const char *slash = memchr( s, '/', (size_t)(end - s) );
        const char *stop = slash ? slash : end;
        size_t size = strlen( p->node[at].path ) + (size_t)(stop - s) + 2, found;
        char *full = malloc( size );
        if (!full) return (size_t)-1;
        snprintf( full, size, "%s/%.*s", p->node[at].path, (int)(stop - s), s );
        found = pfs_find( p, full );
        free( full );
        if (found == (size_t)-1) found = pfs_add( p, at, s, (size_t)(stop - s), 1 );
        else if (!p->node[found].dir) return (size_t)-1;
        if (found == (size_t)-1) return (size_t)-1;
        at = found;
        s = stop + 1;
    }
    return at;
}

static uint32_t dirent_size( size_t name_size ) { return (uint32_t)align_up( name_size + 17, 8 ); }

static unsigned char *write_dirent( unsigned char *out, uint32_t ino, uint32_t type, const char *name )
{
    size_t n = strlen( name );
    put_le32( out, ino );
    put_le32( out + 4, type );
    put_le32( out + 8, (uint32_t)n );
    put_le32( out + 12, dirent_size( n ) );
    memcpy( out + 16, name, n );
    return out + dirent_size( n );
}

/* FlatPathTable.HashFunction */
static uint32_t path_hash( const char *path )
{
    uint32_t hash = 0;
    for (; *path; path++) hash = (uint32_t)(*path >= 'a' && *path <= 'z' ? *path - 32 : *path) + 31 * hash;
    return hash;
}

static void sort_indices( const struct pfs *p, size_t *index, size_t count, int by_name )
{
    for (size_t i = 1; i < count; i++)
        for (size_t k = i; k > 0; k--)
        {
            const struct pfs_node *a = &p->node[index[k - 1]], *b = &p->node[index[k]];
            size_t t;
            if ((by_name ? strcmp( a->name, b->name ) : path_order( a->path, b->path )) <= 0) break;
            t = index[k - 1]; index[k - 1] = index[k]; index[k] = t;
        }
}

/* FSDir.GetAllChildrenDirs: a folder's folders (as the gp4's rootdir sorts them), then each one's */
static void list_folders( const struct pfs *p, size_t dir, size_t *out, size_t *count )
{
    size_t first = *count;
    for (size_t i = 1; i < p->nodes; i++)
        if (p->node[i].dir && p->node[i].parent == dir) out[(*count)++] = i;
    sort_indices( p, out + first, *count - first, 1 );
    for (size_t k = first, end = *count; k < end; k++) list_folders( p, out[k], out, count );
}

static int pfs_push_sig( struct pfs *p, int final, uint64_t block, uint64_t offset, uint64_t size )
{
    if (p->data_sigs == p->sig_cap || p->final_sigs == p->sig_cap)
    {
        size_t cap = p->sig_cap ? 2 * p->sig_cap : 256;
        struct pfs_sig *d = realloc( p->data_sig, cap * sizeof(*d) ), *f;
        if (!d) return -1;
        p->data_sig = d;
        if (!(f = realloc( p->final_sig, cap * sizeof(*f) ))) return -1;
        p->final_sig = f;
        p->sig_cap = cap;
    }
    if (final) p->final_sig[p->final_sigs++] = (struct pfs_sig){ block, offset, size };
    else p->data_sig[p->data_sigs++] = (struct pfs_sig){ block, offset, size };
    return 0;
}

/* PfsBuilder.inoNumberToOffset */
static uint64_t ino_offset( size_t number, int db ) { return BLOCK + (uint64_t)DINODE_S32 * number + 0x64 + (uint64_t)SIG * db; }

/* PfsBuilder.Setup and CalculateDataBlockLayout */
static int pfs_setup( struct job *j, struct pfs *p )
{
    size_t dirs = 0, files = 0, ino;
    struct pfs_inode *in;
    for (size_t i = 1; i < p->nodes; i++)
        if (p->node[i].dir) dirs++;
        else files++;
    p->dirs = malloc( (dirs + 1) * sizeof(size_t) );
    p->files = malloc( (files + 1) * sizeof(size_t) );
    p->layout = malloc( p->nodes * sizeof(size_t) );
    p->inodes = 3 + dirs + files;
    p->inode = calloc( p->inodes, sizeof(*p->inode) );
    p->fpt = malloc( 2 * p->nodes * sizeof(uint32_t) );
    if (!p->dirs || !p->files || !p->layout || !p->inode || !p->fpt) return fail( j, "out of memory", NULL );
    for (size_t i = 1; i < p->nodes; i++)
        if (p->node[i].dir) p->dirs[p->dir_count++] = i;
        else p->files[p->file_count++] = i;
    sort_indices( p, p->dirs, p->dir_count, 0 );
    sort_indices( p, p->files, p->file_count, 0 );

    /* inodes: super root, flat_path_table, uroot, folders and files by path (MakeInode, SetupRootStructure) */
    for (size_t i = 0; i < p->inodes; i++)
    {
        p->inode[i].mode = MODE_RX | MODE_DIR;
        p->inode[i].nlink = 1;
        p->inode[i].flags = FLAG_READONLY | (p->sign ? FLAG_SIGNED : 0);
    }
    p->inode[0].blocks = 1;
    p->inode[0].size = p->inode[0].size_compressed = 0x10000;
    p->inode[0].flags |= FLAG_INTERNAL;
    p->inode[1].mode = MODE_RX | MODE_FILE;
    p->inode[1].blocks = 1;
    p->inode[1].flags |= FLAG_INTERNAL;
    p->inode[2].blocks = 1;
    p->inode[2].size = p->inode[2].size_compressed = 0x10000;
    p->inode[2].nlink = 3;
    p->node[0].ino = 2;
    ino = 3;
    for (size_t k = 0; k < p->dir_count; k++, ino++)
    {
        struct pfs_node *n = &p->node[p->dirs[k]];
        n->ino = ino;
        p->inode[ino].blocks = 1;
        p->inode[ino].size = 0x10000;
        p->inode[ino].nlink = 2;
        p->inode[p->node[n->parent].ino].nlink++;
    }
    for (size_t k = 0; k < p->file_count; k++, ino++)
    {
        struct pfs_node *n = &p->node[p->files[k]];
        n->ino = ino;
        in = &p->inode[ino];
        in->mode = MODE_RX | MODE_FILE;
        in->size = n->size;
        in->size_compressed = n->size_compressed;
        in->blocks = (uint32_t)ceil_div( n->size, BLOCK );
        if (n->nested) in->flags |= FLAG_COMPRESSED;
    }
    if (p->sign)    /* "HACK: Outer PFS images don't use readonly" */
        for (size_t i = 0; i < p->inodes; i++) p->inode[i].flags &= ~(uint32_t)FLAG_READONLY;

    /* each folder's dirents: ".", "..", its folders, then its files */
    for (size_t i = 0; i < p->nodes; i++)
        if (p->node[i].dir)
        {
            p->node[i].size = 2 * dirent_size( 1 );
            for (size_t k = 1; k < p->nodes; k++)
                if (p->node[k].parent == i && k != i) p->node[i].size += dirent_size( strlen( p->node[k].name ) );
            if (p->node[i].size > BLOCK - 280) return fail( j, "too many names in a folder", p->node[i].path );
        }

    /* the data's order: uroot, folders by path, then the files of each folder in GetAllChildrenDirs order */
    p->layout[p->layout_count++] = 0;
    for (size_t k = 0; k < p->dir_count; k++) p->layout[p->layout_count++] = p->dirs[k];
    {
        size_t *order = malloc( (dirs + 1) * sizeof(size_t) ), count = 1;
        if (!order) return fail( j, "out of memory", NULL );
        order[0] = 0;
        list_folders( p, 0, order, &count );
        for (size_t d = 0; d < count; d++)
            for (size_t i = 1; i < p->nodes; i++)
                if (!p->node[i].dir && p->node[i].parent == order[d]) p->layout[p->layout_count++] = i;
        free( order );
    }

    /* flat_path_table (FlatPathTable.Create); LibOrbisPkg adds a collision_resolver when two paths share a
     * hash, which the tiles' few fixed names never do */
    for (size_t k = 1; k < p->layout_count; k++)
    {
        const struct pfs_node *n = &p->node[p->layout[k]];
        uint32_t hash = path_hash( n->path ), value = (uint32_t)n->ino | (n->dir ? 0x20000000u : 0);
        size_t at = p->fpt_count++;
        for (; at > 0 && p->fpt[2 * (at - 1)] > hash; at--)
        {
            p->fpt[2 * at] = p->fpt[2 * (at - 1)];
            p->fpt[2 * at + 1] = p->fpt[2 * (at - 1) + 1];
        }
        if (at > 0 && p->fpt[2 * (at - 1)] == hash) return fail( j, "two paths have the same flat_path_table hash", n->path );
        p->fpt[2 * at] = hash;
        p->fpt[2 * at + 1] = value;
    }

    /* CalculateDataBlockLayout */
    {
        struct pfs_inode *super = &p->inode[0], *fpt = &p->inode[1];
        uint64_t per_block = BLOCK / (p->sign ? DINODE_S32 : DINODE_D32), fpt_size = 8 * p->fpt_count;
        p->inode_blocks = ceil_div( p->inodes, per_block );
        p->table.nlink = 1;
        p->table.flags = p->sign ? 0 : FLAG_READONLY;
        p->table.blocks = (uint32_t)p->inode_blocks;
        p->table.size = p->table.size_compressed = p->inode_blocks * BLOCK;
        p->ndblock = 1;
        if (p->sign)
        {
            uint64_t ib_start;
            if (p->inodes > per_block) return fail( j, "too many inodes in the outer image", NULL );
            if (pfs_push_sig( p, 1, 0, 0x380, 0x5A0 )) return fail( j, "out of memory", NULL );
            for (uint64_t i = 0; i < p->inode_blocks; i++)
            {
                p->table.db[i] = (int64_t)(1 + i);
                if (pfs_push_sig( p, 1, 1 + i, 0xB8 + SIG * i, BLOCK )) return fail( j, "out of memory", NULL );
            }
            p->ndblock += p->inode_blocks;
            super->db[0] = (int64_t)p->inode_blocks + 1;
            if (pfs_push_sig( p, 1, (uint64_t)super->db[0], ino_offset( 0, 0 ), BLOCK )) return fail( j, "out of memory", NULL );
            p->ndblock += super->blocks;
            fpt->db[0] = super->db[0] + 1;
            fpt->size = fpt->size_compressed = fpt_size;
            fpt->blocks = (uint32_t)ceil_div( fpt_size, BLOCK );
            if (pfs_push_sig( p, 1, (uint64_t)fpt->db[0], ino_offset( 1, 0 ), BLOCK )) return fail( j, "out of memory", NULL );
            for (uint32_t i = 1; i < fpt->blocks && i < 12; i++)   /* (signs the first block again, as LibOrbisPkg) */
            {
                fpt->db[i] = (int64_t)p->ndblock++;
                if (pfs_push_sig( p, 1, (uint64_t)fpt->db[0], ino_offset( 1, (int)i ), BLOCK )) return fail( j, "out of memory", NULL );
            }
            p->ndblock++;               /* "DATs I've found include an empty block after the FPT" */
            p->empty_block = p->ndblock++;  /* and the outer image has a block of zeros it does not encrypt */
            ib_start = p->ndblock;
            for (size_t k = 0; k < p->layout_count; k++)
            {
                uint64_t blocks = ceil_div( p->node[p->layout[k]].size, BLOCK );
                if (blocks > 12 + SIGS_PER_BLOCK) return fail( j, "a file is too large for the outer image", NULL );
                if (blocks > 12) p->ndblock++;
            }
            for (size_t k = 0; k < p->layout_count; k++)
            {
                struct pfs_node *n = &p->node[p->layout[k]];
                uint64_t blocks = ceil_div( n->size, BLOCK );
                in = &p->inode[n->ino];
                in->db[0] = (int64_t)p->ndblock;
                in->blocks = (uint32_t)blocks;
                in->size = n->dir ? blocks * BLOCK : n->size;
                if (!in->size_compressed) in->size_compressed = in->size;
                for (int i = 0; (uint64_t)i < blocks && i < 12; i++)
                    if (pfs_push_sig( p, 0, p->ndblock++, ino_offset( n->ino, i ), BLOCK )) return fail( j, "out of memory", NULL );
                if (blocks > 12)
                {
                    if (pfs_push_sig( p, 1, ib_start, ino_offset( n->ino, 12 ), BLOCK )) return fail( j, "out of memory", NULL );
                    for (uint64_t i = 12; i < blocks; i++)
                        if (pfs_push_sig( p, 0, p->ndblock++, ib_start * BLOCK + (i - 12) * SIG, BLOCK )) return fail( j, "out of memory", NULL );
                    ib_start++;
                }
            }
        }
        else
        {
            p->table.db[0] = (int64_t)p->ndblock++;
            for (uint64_t i = 1; i < p->inode_blocks; i++)
            {
                if (i < 12) p->table.db[i] = -1;
                p->ndblock++;
            }
            super->db[0] = (int64_t)p->ndblock;
            p->ndblock += super->blocks;
            fpt->db[0] = (int64_t)p->ndblock++;
            fpt->size = fpt->size_compressed = fpt_size;
            fpt->blocks = (uint32_t)ceil_div( fpt_size, BLOCK );
            for (uint32_t i = 1; i < fpt->blocks && i < 12; i++) fpt->db[i] = (int64_t)p->ndblock++;
            p->ndblock++;               /* the empty block after the FPT, there being no collision_resolver */
            for (size_t k = 0; k < p->layout_count; k++)
            {
                struct pfs_node *n = &p->node[p->layout[k]];
                uint64_t blocks = ceil_div( n->size, BLOCK );
                in = &p->inode[n->ino];
                in->db[0] = (int64_t)p->ndblock;
                in->blocks = (uint32_t)blocks;
                in->size = n->dir ? blocks * BLOCK : n->size;
                if (!in->size_compressed) in->size_compressed = in->size;
                for (uint64_t i = 1; i < blocks && i < 12; i++) in->db[i] = -1;
                p->ndblock += blocks;
            }
        }
        if (p->ndblock < p->min_blocks) p->ndblock = p->min_blocks;
    }
    return 0;
}

static uint64_t pfs_size( const struct pfs *p ) { return p->ndblock * BLOCK; }

/* the fields every inode starts with (0x64 bytes) */
static void write_inode_head( unsigned char *out, const struct pfs_inode *in, uint64_t time )
{
    put_le16( out, in->mode );
    put_le16( out + 2, in->nlink );
    put_le32( out + 4, in->flags );
    put_le64( out + 8, in->size );
    put_le64( out + 16, in->size_compressed );
    for (int i = 0; i < 4; i++) put_le64( out + 24 + 8 * i, time );
    put_le32( out + 96, in->blocks );
}

static void write_pfsc( unsigned char *out, uint64_t image_size, uint64_t header_size )
{
    uint64_t blocks = ceil_div( image_size, BLOCK );
    put_be32( out, 0x50465343 );    /* "PFSC" */
    put_le32( out + 8, 6 );
    put_le32( out + 12, BLOCK );
    put_le64( out + 16, BLOCK );
    put_le64( out + 24, 0x400 );
    put_le64( out + 32, header_size );
    put_le64( out + 40, blocks * BLOCK );
    for (uint64_t i = 0; i <= blocks; i++) put_le64( out + 0x400 + 8 * i, header_size + i * BLOCK );
}

/* PFSCWriter: the header's size, room for a pointer per block */
static uint64_t pfsc_header_size( uint64_t image_size )
{
    uint64_t table = 8 + ceil_div( image_size, BLOCK ) * 8;
    return table + 0x400 <= BLOCK ? BLOCK : BLOCK + ceil_div( table - 0xFC00, BLOCK ) * BLOCK;
}

/* PfsBuilder.WriteImage: out has pfs_size(p) zeroed bytes */
static void pfs_write( const struct pfs *p, unsigned char *out )
{
    unsigned char *h = out;
    put_le64( h, 1 );
    put_le64( h + 8, 20130315 );
    h[26] = 1;                                          /* ReadOnly */
    put_le16( h + 28, p->sign ? 0x1 | 0x4 | 0x8 : 0x8 );  /* Signed | Encrypted | UnknownFlagAlwaysSet */
    put_le32( h + 32, BLOCK );
    put_le64( h + 40, 1 );
    put_le64( h + 48, p->inodes );
    put_le64( h + 56, p->ndblock );
    put_le64( h + 64, p->inode_blocks );
    write_inode_head( h + 0x50, &p->table, p->time );     /* a signed 64-bit inode */
    for (int i = 0; i < 12; i++) put_le64( h + 0x50 + 0x68 + 40 * i + 32, (uint64_t)p->table.db[i] );
    if (p->sign)
    {
        put_le32( h + 0x36C, 1 );
        memcpy( h + 0x370, p->seed, 16 );
    }
    else put_le32( h + 0x368, 1 );

    {
        size_t size = p->sign ? DINODE_S32 : DINODE_D32, per_block = BLOCK / size;
        for (size_t i = 0; i < p->inodes; i++)
        {
            unsigned char *o = out + BLOCK * (1 + i / per_block) + size * (i % per_block);
            write_inode_head( o, &p->inode[i], p->time );
            for (int k = 0; k < 12; k++)
                if (p->sign) put_le32( o + 0x64 + SIG * k + 32, (uint32_t)p->inode[i].db[k] );
                else put_le32( o + 0x64 + 4 * k, (uint32_t)p->inode[i].db[k] );
        }
    }

    {
        unsigned char *d = out + BLOCK * (uint64_t)p->inode[0].db[0];
        d = write_dirent( d, 1, 2, "flat_path_table" );
        write_dirent( d, 2, 3, "uroot" );
    }
    for (size_t i = 0; i < p->fpt_count; i++)
    {
        put_le32( out + BLOCK * (uint64_t)p->inode[1].db[0] + 8 * i, p->fpt[2 * i] );
        put_le32( out + BLOCK * (uint64_t)p->inode[1].db[0] + 8 * i + 4, p->fpt[2 * i + 1] );
    }
    for (size_t k = 0; k < p->layout_count; k++)
    {
        const struct pfs_node *n = &p->node[p->layout[k]];
        unsigned char *d = out + BLOCK * (uint64_t)p->inode[n->ino].db[0];
        if (n->dir)
        {
            size_t self = p->layout[k];
            d = write_dirent( d, (uint32_t)n->ino, 4, "." );
            d = write_dirent( d, (uint32_t)p->node[n->parent].ino, 5, ".." );
            for (size_t i = 0; i < p->dir_count; i++)
                if (p->node[p->dirs[i]].parent == self) d = write_dirent( d, (uint32_t)p->node[p->dirs[i]].ino, 3, p->node[p->dirs[i]].name );
            for (size_t i = 0; i < p->file_count; i++)
                if (p->node[p->files[i]].parent == self) d = write_dirent( d, (uint32_t)p->node[p->files[i]].ino, 2, p->node[p->files[i]].name );
        }
        else if (n->nested)
        {
            write_pfsc( d, pfs_size( n->nested ), n->pfsc_header );
            pfs_write( n->nested, d + n->pfsc_header );
        }
        else if (n->size) memcpy( d, n->data, n->size );
    }

    if (p->sign)
    {
        unsigned char message[20], key[32];
        struct aes data_key, tweak_key;
        uint64_t sectors = ceil_div( pfs_size( p ), 0x1000 );
        /* Crypto.PfsGenSignKey: HMAC(EKPFS, index 2 and the seed); data blocks first, then the blocks of
         * signatures, last pushed first */
        put_le32( message, 2 );
        memcpy( message + 4, p->seed, 16 );
        hmac_sha256( p->ekpfs, 32, message, 20, key );
        for (size_t i = 0; i < p->data_sigs; i++)
        {
            const struct pfs_sig *s = &p->data_sig[i];
            hmac_sha256( key, 32, out + s->block * BLOCK, s->size, out + s->offset );
            put_le32( out + s->offset + 32, (uint32_t)s->block );
        }
        for (size_t i = p->final_sigs; i-- > 0;)
        {
            const struct pfs_sig *s = &p->final_sig[i];
            hmac_sha256( key, 32, out + s->block * BLOCK, s->size, out + s->offset );
            put_le32( out + s->offset + 32, (uint32_t)s->block );
        }
        /* Crypto.PfsGenEncKey: HMAC(EKPFS, index 1 and the seed) = tweak key, data key. Every 0x1000 sector
         * after the header block is encrypted, but the empty block's. */
        put_le32( message, 1 );
        hmac_sha256( p->ekpfs, 32, message, 20, key );
        aes_init( &tweak_key, key );
        aes_init( &data_key, key + 16 );
        for (uint64_t s = 16; s < sectors; s++)
        {
            if (s / 16 == p->empty_block) s += 16;
            if (s >= sectors) break;
            xts_encrypt_sector( &data_key, &tweak_key, out + s * 0x1000, 0x1000, s );
        }
    }
}

/* ------------------------------------------------------------------------------------------------------------
 * param.sfo (SFO/ParamSfo.cs), with the fields of tools/orbis_package.py and PkgBuilder's PUBTOOLINFO and
 * PUBTOOLVER */

struct sfo_value { const char *key; const char *text; uint32_t number, max; };

static size_t sfo_write( const struct sfo_value *v, size_t count, unsigned char *out )
{
    size_t keys = 0, data = 0, key_table = 0x14 + 0x10 * count, data_table, key_at = 0, data_at = 0;
    for (size_t i = 0; i < count; i++)
    {
        keys += strlen( v[i].key ) + 1;
        data += v[i].max;
    }
    data_table = align_up( key_table + keys, 4 );
    if (!out) return data_table + data;
    memset( out, 0, data_table + data );
    put_be32( out, 0x00505346 );
    put_le32( out + 4, 0x101 );
    put_le32( out + 8, (uint32_t)key_table );
    put_le32( out + 12, (uint32_t)data_table );
    put_le32( out + 16, (uint32_t)count );
    for (size_t i = 0; i < count; i++)
    {
        unsigned char *e = out + 0x14 + 0x10 * i;
        size_t key_size = strlen( v[i].key ) + 1;
        put_le16( e, (uint32_t)key_at );
        put_le16( e + 2, v[i].text ? 0x204 : 0x404 );
        put_le32( e + 4, v[i].text ? (uint32_t)strlen( v[i].text ) + 1 : 4 );
        put_le32( e + 8, v[i].max );
        put_le32( e + 12, (uint32_t)data_at );
        memcpy( out + key_table + key_at, v[i].key, key_size );
        if (v[i].text) memcpy( out + data_table + data_at, v[i].text, strlen( v[i].text ) );
        else put_le32( out + data_table + data_at, v[i].number );
        key_at += key_size;
        data_at += v[i].max;
    }
    return data_table + data;
}

/* ------------------------------------------------------------------------------------------------------------
 * The package (PKG/PkgBuilder.cs) */

enum
{
    E_KEYS, E_IMAGE_KEY, E_GENERAL, E_METAS, E_DIGESTS, E_NAMES, E_CHUNK_DAT, E_CHUNK_SHA, E_MANIFEST,
    E_LICENSE_DAT, E_LICENSE_INFO, E_SFO, E_RESERVED, E_FILES
};

struct entry
{
    uint32_t id, name_offset, flags1, flags2, offset, size;
    const char *name;
    const unsigned char *file;      /* an sce_sys file's contents */
};

static const char playgo_manifest[] =
    "\xEF\xBB\xBF<?xml version=\"1.0\" encoding=\"utf-8\" standalone=\"yes\"?>\r\n"
    "<psproject fmt=\"playgo-manifest\" version=\"0990\">\r\n"
    "  <volume>\r\n"
    "    <chunk_info chunk_count=\"1\" scenario_count=\"1\">\r\n"
    "      <scenarios default_id=\"0\">\r\n"
    "        <scenario id=\"0\" type=\"sp\" initial_chunk_count=\"1\" label=\"Scenario #0\">0</scenario>\r\n"
    "      </scenarios>\r\n"
    "    </chunk_info>\r\n"
    "  </volume>\r\n"
    "</psproject>\r\n";

static void meta_bytes( const struct entry *e, unsigned char out[32] )
{
    memset( out, 0, 32 );
    put_be32( out, e->id );
    put_be32( out + 4, e->name_offset );
    put_be32( out + 8, e->flags1 );
    put_be32( out + 12, e->flags2 );
    put_be32( out + 16, e->offset );
    put_be32( out + 20, e->size );
}

/* Rif/LicenseDat.cs: a debug license, its secret encrypted with the debug key and signed */
static void make_license_dat( const struct job *j, unsigned char out[0x400] )
{
    unsigned char id[48] = { 0 }, digest[32];
    memset( out, 0, 0x400 );
    put_be32( out, 0x52494600 );            /* "RIF\0" */
    put_be16( out + 4, 1 );                 /* version */
    put_be16( out + 6, 0xFFFF );
    put_be64( out + 16, 1364222275 );       /* start time */
    put_be64( out + 24, 0x7FFFFFFFFFFFFFFF );
    memcpy( out + 32, j->params->content_id, 36 );
    put_be16( out + 80, 0x200 );            /* Debug_0 */
    put_be16( out + 82, DRM_PS4 );
    put_be16( out + 84, CONTENT_TYPE_GD );
    put_be16( out + 86, 3 );                /* SkuFlag, which ShellCore needs for GD */
    put_be32( out + 100, 1 );               /* Unk_64 */
    memcpy( id, j->params->content_id, 36 );
    sha256( id, 48, digest );
    memcpy( out + 0x260, digest, 16 );      /* secret IV */
    memcpy( out + 0x270, digest + 16, 16 ); /* secret (144 bytes) */
    aes_cbc_encrypt( out + 0x270, 144, rif_debug_key, out + 0x260 );
    sha256( out, 0x300, digest );
    rsa_sign_rif( out + 0x300, digest );
}

/* PlayGo/ChunkDat.cs FromProject */
static void make_chunk_dat( const struct job *j, unsigned char out[416], uint64_t package_size, uint64_t inner_size )
{
    static const uint32_t table[16] = { 256, 32, 288, 2, 304, 9, 320, 16, 352, 32, 384, 2, 400, 12, 336, 16 };
    memset( out, 0, 416 );
    put_le32( out, 0x6f676c70 );            /* "plgo" */
    put_le16( out + 8, 1 );                 /* images */
    put_le16( out + 10, 1 );                /* chunks */
    put_le16( out + 12, 1 );                /* mchunks */
    put_le16( out + 14, 1 );                /* scenarios */
    put_le32( out + 16, 416 );
    put_le16( out + 22, 1 );                /* attrib */
    memset( out + 32, 0xff, 32 );
    memcpy( out + 64, j->params->content_id, 36 );
    for (int i = 0; i < 16; i++) put_le32( out + 0xC0 + 4 * i, table[i] );
    out[0x100] = 0x80;                      /* chunk: flag, layer 0, req_locus 3, 1 mchunk, every language */
    out[0x102] = 3;
    put_le16( out + 0x10E, 1 );
    put_le64( out + 0x110, 0xFFFFFFFFFFFFFFFF );
    memcpy( out + 0x130, "Chunk #0", 8 );
    put_le64( out + 0x148, package_size );  /* mchunk 0: the outer image and what precedes it */
    put_le64( out + 0x158, inner_size );    /* inner mchunk 0 */
    out[0x160] = 1;                         /* scenario: type, 1 initial chunk, 1 chunk */
    put_le16( out + 0x174, 1 );
    put_le16( out + 0x176, 1 );
    memcpy( out + 0x190, "Scenario #0", 11 );
}

static int write_file( struct job *j, const char *path, const unsigned char *data, uint64_t size )
{
    size_t n = strlen( path );
    char *tmp = malloc( n + 5 );
    int fd;
    if (!tmp) return fail( j, "out of memory", NULL );
    memcpy( tmp, path, n );
    memcpy( tmp + n, ".tmp", 5 );
    fd = open( tmp, O_WRONLY | O_CREAT | O_TRUNC, 0644 );
    if (fd < 0)
    {
        fail( j, "cannot create", tmp );
        free( tmp );
        return -1;
    }
    for (uint64_t done = 0; done < size;)
    {
        size_t chunk = size - done > 0x100000 ? 0x100000 : (size_t)(size - done);
        ssize_t w = write( fd, data + done, chunk );
        if (w <= 0)
        {
            close( fd );
            unlink( tmp );
            fail( j, "cannot write", tmp );
            free( tmp );
            return -1;
        }
        done += (uint64_t)w;
    }
    if (close( fd ) || rename( tmp, path ))
    {
        unlink( tmp );
        fail( j, "cannot finish", path );
        free( tmp );
        return -1;
    }
    free( tmp );
    return 0;
}

static int days_in_month( unsigned year, unsigned month )
{
    static const unsigned char days[12] = { 31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31 };
    return month == 2 && (year % 4 == 0 && (year % 100 != 0 || year % 400 == 0)) ? 29 : days[month - 1];
}

/* seconds since 1970 of a UTC date and time */
static uint64_t epoch_seconds( unsigned year, unsigned month, unsigned day, unsigned hms )
{
    int64_t y = (int64_t)year - (month <= 2), era = y / 400, yoe = y - era * 400;
    int64_t doy = (153 * ((int64_t)month + (month > 2 ? -3 : 9)) + 2) / 5 + day - 1;
    int64_t days = era * 146097 + yoe * 365 + yoe / 4 - yoe / 100 + doy - 719468;
    return (uint64_t)(days * 86400 + (hms / 10000) * 3600 + (hms / 100 % 100) * 60 + hms % 100);
}

struct build
{
    struct pfs inner, outer;
    unsigned char *pkg, *sfo, keystone[96], license_dat[0x400], license_info[0x200], chunk_dat[416];
    unsigned char *chunk_sha, *names;
    struct entry entry[E_FILES + 64];
    size_t entries, sfo_size, names_size, sorted[E_FILES + 64];
};

static void build_free( struct build *b )
{
    pfs_free( &b->inner );
    pfs_free( &b->outer );
    free( b->pkg );
    free( b->sfo );
    free( b->chunk_sha );
    free( b->names );
}

static int check_params( struct job *j, const struct hlp_file *files, size_t count )
{
    const struct hlp_params *p = j->params;
    unsigned year = p->date_yyyymmdd / 10000, month = p->date_yyyymmdd / 100 % 100, day = p->date_yyyymmdd % 100;
    if (!ascii_ok( p->content_id, 36 )) return fail( j, "the content ID must be 36 characters", NULL );
    if (!ascii_ok( p->title_id, 9 )) return fail( j, "the title ID must be 9 characters", NULL );
    for (int i = 0; i < 9; i++)
        if (!((p->title_id[i] >= 'A' && p->title_id[i] <= 'Z') || (p->title_id[i] >= '0' && p->title_id[i] <= '9')))
            return fail( j, "the title ID must be capital letters and digits", p->title_id );
    if (memcmp( p->content_id + 7, p->title_id, 9 )) return fail( j, "the content ID does not hold the title ID", p->content_id );
    if (!p->title || !*p->title || strlen( p->title ) > 127 || !utf8_ok( p->title ))
        return fail( j, "the title must be 1-127 bytes of UTF-8 text", NULL );
    if (!p->version || !*p->version || strlen( p->version ) > 7 || !ascii_ok( p->version, strlen( p->version ) ))
        return fail( j, "the version must be 1-7 characters", NULL );
    if (!ascii_ok( j->passcode, 32 )) return fail( j, "the passcode must be 32 characters", NULL );
    if (year < 1970 || year > 9999 || month < 1 || month > 12 || day < 1 || (int)day > days_in_month( year, month ))
        return fail( j, "bad date", NULL );
    if (p->time_hhmmss / 10000 > 23 || p->time_hhmmss / 100 % 100 > 59 || p->time_hhmmss % 100 > 59) return fail( j, "bad time", NULL );
    if (p->dir_count && !p->dirs) return fail( j, "no folder list", NULL );
    for (size_t i = 0; i < p->dir_count; i++)
        if (!path_ok( p->dirs[i] )) return fail( j, "bad folder name", p->dirs[i] ? p->dirs[i] : "(null)" );
    if (count && !files) return fail( j, "no file list", NULL );
    for (size_t i = 0; i < count; i++)
    {
        const char *path = files[i].path;
        if (!path_ok( path )) return fail( j, "bad package path", path ? path : "(null)" );
        if (files[i].size && !files[i].data) return fail( j, "a file has no data", path );
        if (files[i].size > 0x7FFFFFFF) return fail( j, "a file is too large", path );
        if (!strncmp( path, "sce_sys/", 8 ) && !strchr( path + 8, '/' ) && sce_sys_reserved( path + 8 ))
            return fail( j, "the package makes this file itself", path );
        for (size_t k = 0; k < i; k++)
            if (lower_equal( files[k].path, path )) return fail( j, "two files have the same path", path );
    }
    return 0;
}

int hlp_build( const struct hlp_params *params, const struct hlp_file *files, size_t count, const char *out_path,
               char *why, size_t why_size )
{
    static const char zero_passcode[] = "00000000000000000000000000000000";
    struct job job = { params, NULL, why, why_size };
    struct job *j = &job;
    struct build *b;
    unsigned char ekpfs[32], digest[32], meta[32];
    uint64_t pfs_bytes, package_size, body_size, data_offset, chunk_sha_room;
    size_t *by_path = NULL;
    int result = -1;

    if (why && why_size) why[0] = 0;
    if (!params) return fail( j, "no parameters", NULL );
    if (!out_path || !*out_path) return fail( j, "no output path", NULL );
    job.passcode = params->passcode ? params->passcode : zero_passcode;
    if (check_params( j, files, count )) return -1;
    if (!(b = calloc( 1, sizeof(*b) ))) return fail( j, "out of memory", NULL );
    compute_key( j, 1, ekpfs );     /* EKPFS */

    /* the inner image (PfsProperties.MakeInnerPFSProps, BuildFSTree): files as the gp4 lists them, by path,
     * then the keystone; sce_sys files that are package entries are not in it */
    b->inner.time = b->outer.time = epoch_seconds( params->date_yyyymmdd / 10000, params->date_yyyymmdd / 100 % 100,
                                                   params->date_yyyymmdd % 100, params->time_hhmmss );
    b->inner.min_blocks = 0x55;     /* "allocate a minimum of 5.5MiB of blocks for GP" */
    if (pfs_add( &b->inner, (size_t)-1, "", 0, 1 ) == (size_t)-1 || pfs_folders( &b->inner, "sce_sys", 1 ) == (size_t)-1)
    {
        fail( j, "out of memory", NULL );
        goto done;
    }
    for (size_t i = 0; i < params->dir_count; i++)
        if (pfs_folders( &b->inner, params->dirs[i], 1 ) == (size_t)-1)
        {
            fail( j, "a folder is also a file", params->dirs[i] );
            goto done;
        }
    if (!(by_path = malloc( (count + 1) * sizeof(size_t) )))
    {
        fail( j, "out of memory", NULL );
        goto done;
    }
    for (size_t i = 0; i < count; i++)
    {
        size_t k = i;
        for (; k > 0 && strcmp( files[by_path[k - 1]].path, files[i].path ) > 0; k--) by_path[k] = by_path[k - 1];
        by_path[k] = i;
    }
    for (size_t i = 0; i < count; i++)
    {
        const struct hlp_file *f = &files[by_path[i]];
        const char *slash = strrchr( f->path, '/' ), *name = slash ? slash + 1 : f->path;
        size_t parent = pfs_folders( &b->inner, f->path, 0 ), n;
        if (parent == (size_t)-1)
        {
            fail( j, "a file's folder is also a file", f->path );
            goto done;
        }
        if (parent == pfs_find( &b->inner, "/sce_sys" ) && sce_sys_entry( name )) continue;
        if ((n = pfs_add( &b->inner, parent, name, strlen( name ), 0 )) == (size_t)-1)
        {
            fail( j, "out of memory", NULL );
            goto done;
        }
        if (pfs_find( &b->inner, b->inner.node[n].path ) != n)
        {
            fail( j, "a file is also a folder", f->path );
            goto done;
        }
        b->inner.node[n].data = f->data;
        b->inner.node[n].size = b->inner.node[n].size_compressed = f->size;
    }
    make_keystone( job.passcode, b->keystone );
    {
        size_t n = pfs_add( &b->inner, pfs_find( &b->inner, "/sce_sys" ), "keystone", 8, 0 );
        if (n == (size_t)-1)
        {
            fail( j, "out of memory", NULL );
            goto done;
        }
        b->inner.node[n].data = b->keystone;
        b->inner.node[n].size = b->inner.node[n].size_compressed = sizeof(b->keystone);
    }
    if (pfs_setup( j, &b->inner )) goto done;

    /* the outer image (MakeOuterPFSProps): pfs_image.dat, signed and encrypted with keys from the EKPFS */
    b->outer.sign = 1;
    memcpy( b->outer.ekpfs, ekpfs, 32 );
    if (params->seed) memcpy( b->outer.seed, params->seed, 16 );
    {
        size_t n;
        if (pfs_add( &b->outer, (size_t)-1, "", 0, 1 ) == (size_t)-1
            || (n = pfs_add( &b->outer, 0, "pfs_image.dat", 13, 0 )) == (size_t)-1)
        {
            fail( j, "out of memory", NULL );
            goto done;
        }
        b->outer.node[n].nested = &b->inner;
        b->outer.node[n].pfsc_header = pfsc_header_size( pfs_size( &b->inner ) );
        b->outer.node[n].size_compressed = pfs_size( &b->inner );
        b->outer.node[n].size = pfs_size( &b->inner ) + b->outer.node[n].pfsc_header;
    }
    if (pfs_setup( j, &b->outer )) goto done;
    pfs_bytes = pfs_size( &b->outer );

    /* param.sfo with PUBTOOLINFO and PUBTOOLVER (PkgBuilder.BuildPkg) */
    {
        char pubtool[160];
        snprintf( pubtool, sizeof(pubtool), "c_date=%08u,img0_l0_size=%llu,img0_l1_size=0,img0_sc_ksize=512,img0_pc_ksize=832",
                  params->date_yyyymmdd, (unsigned long long)((0x80000 + pfs_bytes + 0xFFFFF) / 0x100000) );
        {
            const struct sfo_value sfo[] =
            {
                { "APP_TYPE", NULL, 1, 4 }, { "APP_VER", params->version, 0, 8 }, { "ATTRIBUTE", NULL, 0, 4 },
                { "CATEGORY", "gd", 0, 4 }, { "CONTENT_ID", params->content_id, 0, 48 },
                { "DOWNLOAD_DATA_SIZE", NULL, 0, 4 }, { "PUBTOOLINFO", pubtool, 0, 0x200 },
                { "PUBTOOLVER", NULL, 0x02890000, 4 }, { "SYSTEM_VER", NULL, 0, 4 }, { "TITLE", params->title, 0, 128 },
                { "TITLE_ID", params->title_id, 0, 12 }, { "VERSION", params->version, 0, 8 },
            };
            size_t n = sizeof(sfo) / sizeof(sfo[0]);
            b->sfo_size = sfo_write( sfo, n, NULL );
            if (!(b->sfo = malloc( b->sfo_size )))
            {
                fail( j, "out of memory", NULL );
                goto done;
            }
            sfo_write( sfo, n, b->sfo );
        }
    }

    /* the entries, in PkgBuilder's order, then sce_sys's files that are entries, as the gp4 lists them */
    {
        static const struct { uint32_t id; const char *name; uint32_t flags1, flags2; } fixed[E_FILES] =
        {
            { 0x10, NULL, 0x60000000, 0 }, { 0x20, NULL, 0xE0000000, 0x3000 }, { 0x80, NULL, 0x60000000, 0 },
            { 0x100, NULL, 0x60000000, 0 }, { 0x1, NULL, 0x40000000, 0 }, { 0x200, NULL, 0x40000000, 0 },
            { 0x1001, "playgo-chunk.dat", 0, 0 }, { 0x1002, "playgo-chunk.sha", 0, 0 },
            { 0x1003, "playgo-manifest.xml", 0, 0 }, { 0x400, NULL, 0x80000000, 0x3000 },
            { 0x401, NULL, 0x80000000, 0x2000 }, { 0x1000, "param.sfo", 0, 0 }, { 0x409, NULL, 0, 0 },
        };
        const char *names[E_FILES + 64];
        size_t name_count = 0, table = 1;
        for (int i = 0; i < E_FILES; i++)
        {
            b->entry[i].id = fixed[i].id;
            b->entry[i].name = fixed[i].name;
            b->entry[i].flags1 = fixed[i].flags1;
            b->entry[i].flags2 = fixed[i].flags2;
        }
        b->entries = E_FILES;
        for (size_t i = 0; i < count; i++)
        {
            const struct hlp_file *f = &files[by_path[i]];
            uint32_t id;
            if (strncmp( f->path, "sce_sys/", 8 ) || strchr( f->path + 8, '/' ) || !(id = sce_sys_entry( f->path + 8 ))) continue;
            if (b->entries == sizeof(b->entry) / sizeof(b->entry[0]))
            {
                fail( j, "too many sce_sys entries", NULL );
                goto done;
            }
            b->entry[b->entries].id = id;
            b->entry[b->entries].name = f->path + 8;
            b->entry[b->entries].size = (uint32_t)f->size;
            b->entry[b->entries].file = f->data;
            b->entries++;
        }
        /* the name table: "" then the names in order */
        for (size_t i = 0; i < b->entries; i++)
            if (b->entry[i].name)
            {
                size_t k = name_count++;
                for (; k > 0 && strcmp( names[k - 1], b->entry[i].name ) > 0; k--) names[k] = names[k - 1];
                names[k] = b->entry[i].name;
            }
        for (size_t i = 0; i < name_count; i++) table += strlen( names[i] ) + 1;
        if (!(b->names = calloc( 1, table )))
        {
            fail( j, "out of memory", NULL );
            goto done;
        }
        b->names_size = 1;
        for (size_t i = 0; i < name_count; i++)
        {
            memcpy( b->names + b->names_size, names[i], strlen( names[i] ) + 1 );
            for (size_t e = 0; e < b->entries; e++)
                if (b->entry[e].name && !strcmp( b->entry[e].name, names[i] )) b->entry[e].name_offset = (uint32_t)b->names_size;
            b->names_size += strlen( names[i] ) + 1;
        }
    }

    /* sizes and offsets */
    b->entry[E_KEYS].size = 2048;
    b->entry[E_IMAGE_KEY].size = 256;
    b->entry[E_GENERAL].size = 0x180;
    b->entry[E_METAS].size = (uint32_t)(32 * b->entries);
    b->entry[E_DIGESTS].size = (uint32_t)(32 * b->entries);
    b->entry[E_NAMES].size = (uint32_t)b->names_size;
    b->entry[E_CHUNK_DAT].size = 416;
    b->entry[E_MANIFEST].size = (uint32_t)(sizeof(playgo_manifest) - 1);
    b->entry[E_LICENSE_DAT].size = 0x400;
    b->entry[E_LICENSE_INFO].size = 0x200;
    b->entry[E_SFO].size = (uint32_t)b->sfo_size;
    b->entry[E_RESERVED].size = 0x2000;
    {
        /* playgo-chunk.sha's room, from PkgBuilder's estimate of the package without it (when the table of
         * metas has the 8 entries before it) */
        uint64_t sum = 0, estimate;
        for (size_t i = 0; i < b->entries; i++)
            sum += align_up( i == E_METAS ? 32 * 8 : i == E_CHUNK_SHA ? 0 : b->entry[i].size, 16 );
        estimate = align_up( BODY_OFFSET + sum, 0x80000 ) + pfs_bytes;
        estimate += (estimate + 16) / 0x10000 * 4;
        chunk_sha_room = estimate / 0x10000 * 4;
    }
    data_offset = BODY_OFFSET;
    for (size_t i = 0; i < b->entries; i++)
    {
        uint64_t size = i == E_CHUNK_SHA ? chunk_sha_room : b->entry[i].size;
        b->entry[i].offset = (uint32_t)data_offset;
        data_offset = align_up( data_offset + size, 16 );
    }
    body_size = align_up( data_offset, 0x80000 ) - BODY_OFFSET;
    package_size = BODY_OFFSET + body_size + pfs_bytes;
    if (package_size > 0xFFFFFFFFu)
    {
        fail( j, "the package would be too large", NULL );
        goto done;
    }
    b->entry[E_CHUNK_SHA].size = (uint32_t)(4 * (package_size / 0x10000));
    if (b->entry[E_CHUNK_SHA].size > chunk_sha_room)
    {
        fail( j, "playgo-chunk.sha has too little room", NULL );
        goto done;
    }
    for (size_t i = 0; i < b->entries; i++)    /* the table of metas is by ID */
    {
        size_t k = i;
        for (; k > 0 && b->entry[b->sorted[k - 1]].id > b->entry[i].id; k--) b->sorted[k] = b->sorted[k - 1];
        b->sorted[k] = i;
    }

    /* the outer image, and PlayGo's hash of every chunk of it */
    if (!(b->pkg = calloc( 1, (size_t)package_size )) || !(b->chunk_sha = calloc( 1, b->entry[E_CHUNK_SHA].size )))
    {
        fail( j, "out of memory", NULL );
        goto done;
    }
    pfs_write( &b->outer, b->pkg + BODY_OFFSET + body_size );
    for (uint64_t c = (BODY_OFFSET + body_size) / 0x10000; c < package_size / 0x10000; c++)
    {
        sha256( b->pkg + c * 0x10000, 0x10000, digest );
        memcpy( b->chunk_sha + 4 * c, digest, 4 );
    }

    /* the header (PkgWriter.WriteHeader), but for the hashes of the body */
    {
        unsigned char *h = b->pkg;
        uint32_t main_size = b->entry[E_KEYS].size + b->entry[E_IMAGE_KEY].size + b->entry[E_GENERAL].size
                             + b->entry[E_METAS].size + b->entry[E_DIGESTS].size;
        memcpy( h, "\x7F" "CNT", 4 );
        put_be32( h + 0x04, 1 );
        put_be32( h + 0x0C, 0xF );
        put_be32( h + 0x10, (uint32_t)b->entries );
        put_be16( h + 0x14, 6 );
        put_be16( h + 0x16, (uint32_t)b->entries );
        put_be32( h + 0x18, 0x2A80 );
        put_be32( h + 0x1C, main_size );
        put_be64( h + 0x20, BODY_OFFSET );
        put_be64( h + 0x28, body_size );
        memcpy( h + 0x40, params->content_id, 36 );
        put_be32( h + 0x70, DRM_PS4 );
        put_be32( h + 0x74, CONTENT_TYPE_GD );
        put_be32( h + 0x78, 0x08000000 | 0x02000000 );
        put_be32( h + 0x7C, (uint32_t)(BODY_OFFSET + body_size) );     /* promote_size */
        put_be32( h + 0x80, 0x20161020 );
        put_be32( h + 0x84, 0x1738551 );
        put_be32( h + 0x9C, 1 );
        put_be32( h + 0x400, 1 );
        put_be32( h + 0x404, 1 );
        put_be64( h + 0x408, 0x80000000000003CCull );
        put_be64( h + 0x410, BODY_OFFSET + body_size );
        put_be64( h + 0x418, pfs_bytes );
        put_be64( h + 0x428, package_size );
        put_be64( h + 0x430, package_size );
        put_be32( h + 0x438, 0x10000 );
        put_be32( h + 0x43C, 0xD0000 );
        sha256( b->pkg + BODY_OFFSET + body_size, pfs_bytes, h + 0x440 );
        sha256( b->pkg + BODY_OFFSET + body_size, 0x10000, h + 0x460 );
    }

    /* the body (PkgWriter.WriteBody), with GENERAL_DIGESTS (Pkg.CalcGeneralDigests) */
    {
        unsigned char *p = b->pkg, key[32];
        static const char major[] = "ATTRIBUTE0x00000000CATEGORYgdFORMATPUBTOOLVER0x02890000";
        struct sha256 s;
        unsigned char *e;
        /* ENTRY_KEYS: the seed digest, then 7 derived keys' digests and their RSA forms (key 0: the passcode) */
        e = p + b->entry[E_KEYS].offset;
        {
            unsigned char id[48] = { 0 };
            memcpy( id, params->content_id, 36 );
            sha256( id, 48, e );
        }
        for (uint32_t i = 0; i < 7; i++)
        {
            compute_key( j, i, key );
            sha256( key, 32, e + 32 + 32 * i );
            for (int k = 0; k < 32; k++) e[32 + 32 * i + k] ^= key[k];
            rsa_encrypt_key( e + 256 + 256 * i, pkg_public_keys[i], i ? key : (const unsigned char *)job.passcode );
        }
        rsa_encrypt_key( p + b->entry[E_IMAGE_KEY].offset, fake_modulus, ekpfs );
        /* GENERAL_DIGESTS */
        e = p + b->entry[E_GENERAL].offset;
        put_be16( e, 0xD256 );
        put_be16( e + 2, 0x100 );
        put_be32( e + 28, 0x2 | 0x4 | 0x8 | 0x20 | 0x40 );
        sha256( major, sizeof(major) - 1, e + 32 + 32 * 4 );                /* major param */
        {
            unsigned char content[36 + 12 + 8 + 64] = { 0 };
            memcpy( content, params->content_id, 36 );
            put_be32( content + 48, DRM_PS4 );
            put_be32( content + 52, CONTENT_TYPE_GD );
            memcpy( content + 56, p + 0x440, 32 );
            memcpy( content + 88, e + 32 + 32 * 4, 32 );
            sha256( content, sizeof(content), e + 32 );                     /* content */
        }
        memcpy( e + 32 + 32, p + 0x440, 32 );                               /* game: the image's */
        sha256_init( &s );
        sha256_update( &s, p, 64 );
        sha256_update( &s, p + 0x400, 128 );
        sha256_final( &s, e + 32 + 64 );                                    /* header */
        sha256( b->sfo, b->sfo_size, e + 32 + 32 * 5 );                     /* param */
        /* METAS, ENTRY_NAMES and the rest */
        for (size_t i = 0; i < b->entries; i++)
        {
            meta_bytes( &b->entry[b->sorted[i]], meta );
            memcpy( p + b->entry[E_METAS].offset + 32 * i, meta, 32 );
        }
        memcpy( p + b->entry[E_NAMES].offset, b->names, b->names_size );
        make_chunk_dat( j, b->chunk_dat, package_size, pfs_size( &b->inner ) );
        memcpy( p + b->entry[E_CHUNK_DAT].offset, b->chunk_dat, 416 );
        memcpy( p + b->entry[E_CHUNK_SHA].offset, b->chunk_sha, b->entry[E_CHUNK_SHA].size );
        memcpy( p + b->entry[E_MANIFEST].offset, playgo_manifest, sizeof(playgo_manifest) - 1 );
        make_license_dat( j, p + b->entry[E_LICENSE_DAT].offset );
        e = p + b->entry[E_LICENSE_INFO].offset;
        memcpy( e, params->content_id, 36 );
        put_be32( e + 68, CONTENT_TYPE_GD );
        put_be32( e + 76, 1 );
        memcpy( p + b->entry[E_SFO].offset, b->sfo, b->sfo_size );
        for (size_t i = E_FILES; i < b->entries; i++)
            if (b->entry[i].size) memcpy( p + b->entry[i].offset, b->entry[i].file, b->entry[i].size );
        /* the encrypted entries: AES-CBC with a key and IV from their meta and a derived key */
        for (size_t i = 0; i < b->entries; i++)
            if (b->entry[i].flags1 & 0x80000000)
            {
                unsigned char seed[64];
                meta_bytes( &b->entry[i], seed );
                compute_key( j, b->entry[i].flags2 >> 12 & 0xF, seed + 32 );
                sha256( seed, 64, key );
                aes_cbc_encrypt( p + b->entry[i].offset, b->entry[i].size, key + 16, key );
            }
    }

    /* PkgBuilder.CalcBodyDigests and FinishPkg */
    {
        unsigned char *p = b->pkg, *digests = p + b->entry[E_DIGESTS].offset;
        static const int sc[5] = { E_KEYS, E_IMAGE_KEY, E_GENERAL, E_METAS, E_DIGESTS };
        struct sha256 s;
        for (size_t i = 1; i < b->entries; i++)
        {
            const struct entry *e = &b->entry[b->sorted[i]];
            sha256( p + e->offset, e->size, digests + 32 * i );
        }
        sha256( p + BODY_OFFSET, body_size, p + 0x160 );                    /* body */
        sha256( digests, b->entry[E_DIGESTS].size, p + 0x140 );             /* digest table */
        sha256_init( &s );
        for (int i = 0; i < 5; i++) sha256_update( &s, p + b->entry[sc[i]].offset, b->entry[sc[i]].size );
        sha256_final( &s, p + 0x100 );                                      /* SC entries 1 */
        sha256_init( &s );
        for (int i = 0; i < 4; i++) sha256_update( &s, p + b->entry[sc[i]].offset, sc[i] == E_METAS ? 6 * 0x20 : b->entry[sc[i]].size );
        sha256_final( &s, p + 0x120 );                                      /* SC entries 2 */
        sha256( p, 0xFE0, p + 0xFE0 );
        sha256( p, 0x1000, digest );
        rsa_encrypt_key( p + 0x1000, pkg_public_keys[3], digest );          /* Keys.PkgSignKey */
    }

    result = write_file( j, out_path, b->pkg, package_size );
done:
    free( by_path );
    build_free( b );
    free( b );
    return result;
}
