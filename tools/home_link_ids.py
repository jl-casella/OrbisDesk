# SPDX-License-Identifier: LGPL-2.1-or-later
"""PS4 Home-screen tile IDs (docs/HOME_TILES.md), the same as native/home_link.h makes them on the console.

A tile's title ID is ORBL and its 5-digit slot number; its content ID is IV0000-<tile>_00-ORBISDESKLK<slot>, 36
characters. OrbisDesk itself is ORBW00002 and the probes are ORBB/ORBP: neither prefix is a tile's."""
import re

PREFIX = 'ORBL'
ORBISDESK_TITLE = 'ORBW00002'


def valid(tile):
    return bool(re.fullmatch(PREFIX + r'[0-9]{5}', tile or '')) and tile[4:] != '00000'


def tile_id(slot):
    if not 1 <= slot <= 99999:
        raise ValueError('slot out of range: %r' % slot)
    return '%s%05d' % (PREFIX, slot)


def content_id(tile):
    if not valid(tile):
        raise ValueError('not a tile ID: %r' % tile)
    value = 'IV0000-%s_00-ORBISDESKLK%s' % (tile, tile[4:])
    assert len(value) == 36
    return value


def title(slot):
    """the Home-screen name of a prebuilt slot's package (per-game names need packages made on the console)"""
    return 'OrbisDesk Link %d' % slot
