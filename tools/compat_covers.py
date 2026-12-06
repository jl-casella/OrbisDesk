#!/usr/bin/env python3
# SPDX-License-Identifier: LGPL-2.1-or-later
"""Covers for the compatibility site, resolved when the site is built (tools/build-compat-site.py --covers steam).

Order, as Big Picture finds a non-Steam game's cover (native/steam/steam_nonsteam.cpp, steam_covers.cpp):
1. the Steam app id a report gives;
2. else the game's name searched on Steam's store (IStoreQueryService/SearchSuggestions), keeping only a full game
   whose store name is the same game (StoreNameMatches, ported below); when none is, the site alone also takes a
   numbered title sold under a subtitle (sequel_subtitle_matches: "Max Payne 2: The Fall of Max Payne");
3. else nothing: the page draws the name's initials.
Only Steam's own art URLs (shared.akamai.steamstatic.com/store_item_assets/steam/apps/<app>/) are kept. The site
links to them; no image is copied into the repository or the site. Big Picture's Wikipedia covers are not used:
on a public page they would be republished non-free images. Standard library only.
"""
import json
import re
import urllib.parse
import urllib.request

ART_HOST = 'https://shared.akamai.steamstatic.com/store_item_assets/'
# compat/covers.json may name an image for a game Steam does not sell: https only, these hosts only, an image path.
# site/app.js checks the same pattern before loading one.
IMAGE_HOSTS = ('cdn2.steamgriddb.com', 'shared.akamai.steamstatic.com', 'cdn.akamai.steamstatic.com',
               'cdn.cloudflare.steamstatic.com', 'steamcdn-a.akamaihd.net')
IMAGE_URL = re.compile(r'^https://(?:' + '|'.join(re.escape(h) for h in IMAGE_HOSTS) +
                       r')/[A-Za-z0-9/_.-]+\.(?:jpe?g|png|webp)(?:\?t=[0-9]+)?$', re.IGNORECASE)
USER_AGENT = 'OrbisDesk-compatibility-site/1.0 (+https://github.com/jl-casella/OrbisDesk)'
STORE_GAME = 0
EDITIONS = ['edition', 'goty', 'game of the year', 'complete', 'deluxe', 'gold', 'platinum', "collector's",
            'collectors', 'special', 'definitive', 'ultimate', 'anniversary', "director's cut", 'enhanced',
            'remastered', 'black', 'limited', 'premium', 'pc']
EDITION_WORDS = {'edition', 'goty', 'game', 'year', 'complete', 'deluxe', 'gold', 'platinum', 'collectors', 'special',
                 'definitive', 'ultimate', 'anniversary', 'directors', 'cut', 'enhanced', 'remastered', 'black',
                 'limited', 'premium', 'pc', 'version'}
ROMAN = ['ii', 'iii', 'iv', 'v', 'vi', 'vii', 'viii', 'ix', 'x']
SMALL = {'the', 'a', 'an', 'of', 'and'}


def _quote(text):
    return urllib.parse.quote(text, safe='-_.~')


def suggest_url(term):
    data = {'search_term': term, 'max_results': 10, 'context': {'language': 'english', 'country_code': 'US'},
            'filters': {'type_filters': {'include_apps': True}}}
    return ('https://api.steampowered.com/IStoreQueryService/SearchSuggestions/v1?input_json='
            + _quote(json.dumps(data, separators=(',', ':'))))


def items_url(apps):
    data = {'ids': [{'appid': a} for a in apps], 'context': {'language': 'english', 'country_code': 'US'},
            'data_request': {'include_assets': True}}
    return ('https://api.steampowered.com/IStoreBrowseService/GetItems/v1?input_json='
            + _quote(json.dumps(data, separators=(',', ':'))))


def parse_suggest(body):
    try:
        ids = json.loads(body)['response']['ids']
    except (ValueError, KeyError, TypeError):
        return []
    apps = []
    for item in ids if isinstance(ids, list) else []:
        app = item.get('appid') if isinstance(item, dict) else None
        if isinstance(app, int) and 0 < app < 0x80000000:
            apps.append(app)
        if len(apps) >= 8:
            break
    return apps


def parse_items(body):
    """{app: {'type', 'name', 'portrait', 'landscape'}}, only Steam's own relative asset paths."""
    try:
        items = json.loads(body)['response']['store_items']
    except (ValueError, KeyError, TypeError):
        return {}
    art = {}
    for item in items if isinstance(items, list) else []:
        if not isinstance(item, dict) or item.get('success') != 1:
            continue
        app = item.get('id')
        if not isinstance(app, int) or not 0 < app <= 0xffffffff:
            continue
        assets = item.get('assets') or {}
        fmt = assets.get('asset_url_format') or ''
        if '${FILENAME}' not in fmt or '://' in fmt or '..' in fmt:
            fmt = ''

        def url(file):
            if not fmt or not isinstance(file, str) or not file or '..' in file or '://' in file:
                return ''
            return ART_HOST + fmt.replace('${FILENAME}', file)

        art[app] = {'type': item.get('type') if isinstance(item.get('type'), int) else -1,
                    'name': item.get('name') if isinstance(item.get('name'), str) else '',
                    'portrait': url(assets.get('library_capsule')), 'landscape': url(assets.get('header'))}
    return art


def search_terms(name):
    """StoreSearchTerms for a name the reporter typed (no program folder): at most five, no repeats."""
    terms = []

    def squeeze(text):
        text = re.sub(r' +', ' ', text).strip(' ')
        return text.rstrip(' -:')

    def add(term):
        t = squeeze(term)
        if len(t) < 3 or len(terms) >= 5 or any(have.lower() == t.lower() for have in terms):
            return
        terms.append(t)

    plain, depth = '', 0
    for c in name.replace('™', '').replace('®', '').replace('©', ''):
        if c in '([':
            depth += 1
        elif c in ')]' and depth:
            depth -= 1
        elif depth:
            continue
        else:
            plain += ' ' if c in '_.' else c
    plain = squeeze(plain)
    add(plain)
    trimmed, cut = plain, True
    while cut:
        cut = False
        for word in EDITIONS:
            if trimmed.lower().endswith(' ' + word) and len(trimmed) > len(word) + 1:
                trimmed, cut = squeeze(trimmed[:-(len(word) + 1)]), True
                break
    add(trimmed)
    for sep in (' - ', ':'):
        at = trimmed.find(sep)
        if at >= 3:
            add(trimmed[:at])
    return terms


def _words(text):
    words = []
    for word in re.split(r'[^a-z0-9]+', text.replace("'", '').lower()):
        if not word or not word.isascii():
            continue
        if word in ROMAN:
            word = str(ROMAN.index(word) + 2)
        if word not in SMALL:
            words.append(word)
    return words


def name_matches(name, found):
    """StoreNameMatches: the same game, editions and years aside; or the title without its subtitle."""
    mine, theirs = _words(name), _words(found)
    if not mine or not theirs:
        return False
    have, other = set(mine), set(theirs)

    def sequels(words):
        return {w for w in words if w.isdigit() and len(w) <= 2 and w != '0'}

    if sequels(have) != sequels(other):
        return False

    def spare(src, than):
        return all(w in than or w in EDITION_WORDS or (w.isdigit() and len(w) == 4) for w in src)

    if spare(other, have) and spare(have, other):
        return True
    title = name
    for sep in (' - ', ':'):
        at = title.rfind(sep)
        if at > 0:
            title = title[:at]
            break
    main = _words(title)
    if not main or len(main) == len(mine):
        return False
    return all(w in other for w in main) and spare(other, have)


def sequel_subtitle_matches(name, found):
    """The site's second chance, after no store name matched: a numbered title the store sells under a subtitle
    ("Max Payne 2" for "Max Payne 2: The Fall of Max Payne"). Only when the name ends with its sequel number and the
    store name before ':' or ' - ' is exactly that name, so "Half-Life" never takes "Half-Life: Blue Shift". Big
    Picture's StoreNameMatches has no such pass; it is the site's only."""
    mine = _words(name)
    if len(mine) < 2 or not (mine[-1].isdigit() and len(mine[-1]) <= 2 and mine[-1] != '0'):
        return False
    for sep in (':', ' - '):
        at = found.find(sep)
        if at > 0:
            return _words(found[:at]) == mine and bool(_words(found[at + len(sep):]))
    return False


def image_url_ok(url):
    """An image URL compat/covers.json may give: https, an allowed host, no port, user, '..' or other query."""
    return isinstance(url, str) and len(url) <= 300 and '..' not in url and bool(IMAGE_URL.match(url))


def _fetch(url):
    request = urllib.request.Request(url, headers={'User-Agent': USER_AGENT})
    try:
        with urllib.request.urlopen(request, timeout=20) as response:
            return response.status, response.read(4 << 20)
    except Exception:  # network trouble means no cover, never a failed build
        return 0, b''


def _art_ok(app, url):
    return isinstance(url, str) and url.startswith(ART_HOST + 'steam/apps/%d/' % app) and '..' not in url


def cover_for(name, app, fetch=_fetch):
    """{'app', 'source', 'portrait', 'landscape'} or None."""
    if app:
        status, body = fetch(items_url([app]))
        art = parse_items(body).get(app, {}) if status == 200 else {}
        portrait = art.get('portrait') or ART_HOST + 'steam/apps/%d/library_600x900.jpg' % app
        landscape = art.get('landscape') or ART_HOST + 'steam/apps/%d/header.jpg' % app
        return {'app': app, 'source': 'report', 'portrait': portrait if _art_ok(app, portrait) else '',
                'landscape': landscape if _art_ok(app, landscape) else ''}
    looser = []  # (candidate, entry) a store subtitle away from the name: used only when nothing matched exactly
    for term in search_terms(name):
        status, body = fetch(suggest_url(term))
        found = parse_suggest(body) if status == 200 else []
        if not found:
            continue
        status, body = fetch(items_url(found))
        if status != 200:
            continue
        art = parse_items(body)
        for candidate in found:
            entry = art.get(candidate)
            if not entry or entry['type'] != STORE_GAME:
                continue
            if name_matches(name, entry['name']):
                cover = _search_cover(candidate, entry)
                if cover:
                    return cover
            elif sequel_subtitle_matches(name, entry['name']):
                looser.append((candidate, entry))
    for candidate, entry in looser:
        cover = _search_cover(candidate, entry)
        if cover:
            return cover
    return None


def _search_cover(candidate, entry):
    portrait = entry['portrait'] if _art_ok(candidate, entry['portrait']) else ''
    landscape = entry['landscape'] if _art_ok(candidate, entry['landscape']) else ''
    if portrait or landscape:
        return {'app': candidate, 'source': 'search', 'portrait': portrait, 'landscape': landscape}
    return None
