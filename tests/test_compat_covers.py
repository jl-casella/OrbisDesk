#!/usr/bin/env python3
# SPDX-License-Identifier: LGPL-2.1-or-later
"""Host checks for the compatibility site's covers (tools/compat_covers.py), with Steam's answers faked: no network."""
import json
import pathlib
import subprocess
import sys
import tempfile
import urllib.parse

ROOT = pathlib.Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / 'tools'))
sys.path.insert(0, str(ROOT / 'tests'))
import compat_covers as cc  # noqa: E402

ART = cc.ART_HOST + 'steam/apps/%d/'
SAMPLE = {'schema': 1, 'game': 'x', 'exe': 'x.exe', 'source': 'other', 'bits': '32', 'status': 'works',
          'orbisdesk': {'version': '05.76'}, 'console': {'model': 'ps4-pro', 'firmware': '12.50'},
          'execution_mode': 'auto',
          'overlay': {'fps_limit': '30', 'renderer': 'default', 'controller': 'generic', 'cursor': 'game',
                      'key_mapping': 'none', 'frame_gen': False, 'stretch': False, 'swap_sticks': False,
                      'swap_buttons': False, 'right_stick_mouse': False},
          'comment': '', 'date': '2026-12-05', 'source_issue': 169, 'exported': False}


def item(app, name, kind=0, fmt=None):
    return {'id': app, 'success': 1, 'type': kind, 'name': name,
            'assets': {'asset_url_format': fmt or 'steam/apps/%d/${FILENAME}?t=1' % app,
                       'library_capsule': 'library_600x900.jpg', 'header': 'header.jpg'}}


def fake(store):
    """store: {'suggest': {term: [apps]}, 'items': {app: item}, 'down': bool}"""
    calls = []

    def fetch(url):
        calls.append(url)
        if store.get('down'):
            return 0, b''
        query = json.loads(urllib.parse.parse_qs(urllib.parse.urlsplit(url).query)['input_json'][0])
        if 'SearchSuggestions' in url:
            apps = store['suggest'].get(query['search_term'], [])
            return 200, json.dumps({'response': {'ids': [{'appid': a} for a in apps]}}).encode()
        assert 'GetItems' in url and query['data_request'] == {'include_assets': True}
        items = [store['items'][i['appid']] for i in query['ids'] if i['appid'] in store['items']]
        return 200, json.dumps({'response': {'store_items': items}}).encode()
    return fetch, calls


def test_names():
    yes = [('Need for Speed Most Wanted', 'Need for Speed™ Most Wanted'), ('Half-Life', 'Half-Life'),
           ('Grand Theft Auto IV', 'Grand Theft Auto IV: The Complete Edition'), ('Portal 2', 'Portal II'),
           ('The Witcher 3: Wild Hunt', 'The Witcher 3'), ('Alan Wake', "Alan Wake's American Nightmare")]
    no = [('Need for Speed Underground', 'Need for Speed Underground 2'), ('Portal', 'Portal 2'),
          ('Half-Life', 'Half-Life: Blue Shift'), ('Alan Wake', "Alan Wake's American Nightmare")]
    for name, found in yes[:-1]:
        assert cc.name_matches(name, found), (name, found)
    for name, found in no:
        assert not cc.name_matches(name, found), (name, found)
    assert cc.search_terms('Grand Theft Auto IV: Complete Edition (Steam)') == [
        'Grand Theft Auto IV: Complete Edition', 'Grand Theft Auto IV']
    assert cc.search_terms('Need for Speed™ Most Wanted') == ['Need for Speed Most Wanted']
    assert cc.search_terms('MDK') == ['MDK'] and cc.search_terms('X') == []


def test_report_app_id():
    fetch, calls = fake({'suggest': {}, 'items': {70: item(70, 'Half-Life')}})
    cover = cc.cover_for('Half-Life', 70, fetch)
    assert cover == {'app': 70, 'source': 'report', 'portrait': ART % 70 + 'library_600x900.jpg?t=1',
                     'landscape': ART % 70 + 'header.jpg?t=1'}, cover
    assert len(calls) == 1 and 'SearchSuggestions' not in calls[0]
    fetch, _ = fake({'down': True})  # Steam unreachable: the app id still gives its standard art paths
    assert cc.cover_for('Half-Life', 70, fetch)['portrait'] == ART % 70 + 'library_600x900.jpg'


def test_search():
    store = {'suggest': {'Need for Speed Underground': [11, 12, 13]},
             'items': {11: item(11, 'Need for Speed Underground 2'), 12: item(12, 'NFS Underground Soundtrack', 4),
                       13: item(13, 'Need for Speed Underground')}}
    fetch, _ = fake(store)
    cover = cc.cover_for('Need for Speed Underground', None, fetch)
    assert cover['app'] == 13 and cover['source'] == 'search', cover
    # a DLC of the same name or another game only: no cover, never another game's art
    store['items'][13] = item(13, 'Need for Speed Underground', 4)
    fetch, _ = fake(store)
    assert cc.cover_for('Need for Speed Underground', None, fetch) is None
    # art outside Steam's own asset paths is dropped
    store['items'][13] = item(13, 'Need for Speed Underground', 0, fmt='https://evil.example/${FILENAME}')
    fetch, _ = fake(store)
    assert cc.cover_for('Need for Speed Underground', None, fetch) is None
    fetch, _ = fake({'down': True})
    assert cc.cover_for('Anything At All', None, fetch) is None


def test_sequel_subtitle():
    assert cc.sequel_subtitle_matches('Max Payne 2', 'Max Payne 2: The Fall of Max Payne')
    assert cc.sequel_subtitle_matches('Portal II', 'Portal 2 - Something')
    for name, found in (('Half-Life', 'Half-Life: Blue Shift'), ('Max Payne', 'Max Payne 2: The Fall of Max Payne'),
                        ('Max Payne 2', 'Max Payne 3: Anything'), ('Max Payne 2', 'Max Payne 2'),
                        ('Max Payne 2', 'Max Payne 2:'), ('2', '2: Two')):
        assert not cc.sequel_subtitle_matches(name, found), (name, found)
    store = {'suggest': {'Max Payne 2': [12150]}, 'items': {12150: item(12150, 'Max Payne 2: The Fall of Max Payne')}}
    fetch, _ = fake(store)
    assert cc.cover_for('Max Payne 2', None, fetch)['app'] == 12150
    # an exact store name wins over a subtitled one, whatever their order
    store = {'suggest': {'Half-Life 2': [380, 220]},
             'items': {380: item(380, 'Half-Life 2: Episode One'), 220: item(220, 'Half-Life 2')}}
    fetch, _ = fake(store)
    assert cc.cover_for('Half-Life 2', None, fetch)['app'] == 220
    store['items'][220] = item(220, 'Half-Life 2', 4)  # no exact game at all: the subtitled one is the fallback
    fetch, _ = fake(store)
    assert cc.cover_for('Half-Life 2', None, fetch)['app'] == 380


def test_site_splits_games_sharing_an_exe():
    import compat_report as cr
    with tempfile.TemporaryDirectory() as temp:
        out = pathlib.Path(temp) / 'out'

        def put(issue, game):
            report = dict(json.loads(json.dumps(SAMPLE)), game=game, exe='speed2.exe', source_issue=issue)
            path = pathlib.Path(temp) / cr.report_path('', report)
            path.parent.mkdir(parents=True, exist_ok=True)
            path.write_text(cr.dump(report))

        def build():
            subprocess.run([sys.executable, str(ROOT / 'tools' / 'build-compat-site.py'), '--root', temp, '--out',
                            str(out), '--releases', '04.42'], check=True, stdout=subprocess.DEVNULL)
            return {g['slug']: g for g in json.loads((out / 'compat.json').read_text())['games']}

        put(169, 'Need for Speed Most Wanted')
        put(170, "Need for Speed Most Wanted")  # same game again: still one entry, under the plain exe slug
        assert list(build()) == ['speed2']
        put(178, 'Need for Speed Underground 2')
        mw = 'https://cdn2.steamgriddb.com/grid/0123abcd4567ef.png'
        u2 = 'https://cdn2.steamgriddb.com/grid/89abcdef0123.png'
        (pathlib.Path(temp) / 'compat' / 'covers.json').write_text(json.dumps({
            'speed2': mw, 'speed2-need-for-speed-underground-2': u2}))
        games = build()
        assert sorted(games) == ['speed2-need-for-speed-most-wanted', 'speed2-need-for-speed-underground-2'], games
        assert [r['source_issue'] for r in games['speed2-need-for-speed-most-wanted']['reports']] == [169, 170]
        assert games['speed2-need-for-speed-underground-2']['cover'] == {'source': 'override', 'url': u2}
        assert 'cover' not in games['speed2-need-for-speed-most-wanted']  # the shared exe slug names neither
        assert all('base_slug' not in g and 'shared_exe' not in g for g in games.values())


def test_site_build_without_network():
    import compat_report as cr  # noqa: F401
    with tempfile.TemporaryDirectory() as temp:
        out = pathlib.Path(temp) / 'out'
        (pathlib.Path(temp) / 'compat' / 'reports').mkdir(parents=True)
        subprocess.run([sys.executable, str(ROOT / 'tools' / 'build-compat-site.py'), '--root', temp, '--out',
                        str(out), '--releases', '04.42'], check=True, stdout=subprocess.DEVNULL)
        assert json.loads((out / 'compat.json').read_text())['games'] == []
        (pathlib.Path(temp) / 'compat' / 'covers.json').write_text('{"speed2": "sometimes"}')
        bad = subprocess.run([sys.executable, str(ROOT / 'tools' / 'build-compat-site.py'), '--root', temp, '--out',
                              str(out), '--releases', '04.42'], capture_output=True, text=True)
        assert bad.returncode and 'covers.json' in bad.stderr
        (pathlib.Path(temp) / 'compat' / 'covers.json').write_text('{"speed2": "none", "mdk": 38450}')
        subprocess.run([sys.executable, str(ROOT / 'tools' / 'build-compat-site.py'), '--root', temp, '--out',
                        str(out), '--releases', '04.42'], check=True, stdout=subprocess.DEVNULL)
        # an image URL for a game Steam does not sell: kept as given, without --covers and without network
        import compat_report as cr
        report = dict(json.loads(json.dumps(SAMPLE)), game='Need for Speed Most Wanted', exe='speed2.exe')
        path = pathlib.Path(temp) / cr.report_path('', report)
        path.parent.mkdir(parents=True)
        path.write_text(cr.dump(report))
        good = 'https://cdn2.steamgriddb.com/grid/0123abcd4567ef.png'
        (pathlib.Path(temp) / 'compat' / 'covers.json').write_text(json.dumps({'speed2': good}))
        subprocess.run([sys.executable, str(ROOT / 'tools' / 'build-compat-site.py'), '--root', temp, '--out',
                        str(out), '--releases', '04.42'], check=True, stdout=subprocess.DEVNULL)
        game = json.loads((out / 'compat.json').read_text())['games'][0]
        assert game['cover'] == {'source': 'override', 'url': good}, game
        for bad_url in ('http://cdn2.steamgriddb.com/grid/a.png', 'https://evil.example/a.png',
                        'https://cdn2.steamgriddb.com/grid/a.svg', 'https://cdn2.steamgriddb.com:8443/grid/a.png',
                        'https://user@cdn2.steamgriddb.com/grid/a.png', 'https://cdn2.steamgriddb.com/../a.png',
                        'https://cdn2.steamgriddb.com/grid/a.png?x=1', 'https://cdn2.steamgriddb.com.evil.example/a.png',
                        'javascript:alert(1)//a.png'):
            assert not cc.image_url_ok(bad_url), bad_url
            (pathlib.Path(temp) / 'compat' / 'covers.json').write_text(json.dumps({'speed2': bad_url}))
            bad = subprocess.run([sys.executable, str(ROOT / 'tools' / 'build-compat-site.py'), '--root', temp,
                                  '--out', str(out), '--releases', '04.42'], capture_output=True, text=True)
            assert bad.returncode and 'covers.json' in bad.stderr, bad_url
        assert cc.image_url_ok('https://shared.akamai.steamstatic.com/store_item_assets/steam/apps/70/header.jpg?t=17')
    page = (ROOT / 'site' / 'app.js').read_text()
    js_hosts = page[page.index('var IMAGE_URL'):].split('\n', 1)[0]
    for host in cc.IMAGE_HOSTS:  # the page loads only what the build accepts
        assert host.replace('.', '\\.') in js_hosts, host
    assert js_hosts.count('|') == len(cc.IMAGE_HOSTS) - 1 + 2  # the hosts, then jpe?g|png|webp
    assert "referrerPolicy = 'no-referrer'" in page and "var ART = '" + cc.ART_HOST + "steam/apps/';" in page


if __name__ == '__main__':
    for name, test in sorted(globals().items()):
        if name.startswith('test_'):
            test()
            print('ok', name)
