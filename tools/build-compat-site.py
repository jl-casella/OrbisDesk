#!/usr/bin/env python3
# SPDX-License-Identifier: LGPL-2.1-or-later
"""Build the compatibility site: copy site/ and write compat.json from compat/reports/**.json.

Every report is validated again (tools/compat_report.py), so a bad hand-edited file fails the build instead of the
page. The header and tab icon (icon.png) is the app's own PKG icon, drawn by tools/make-app-icon.py at build time, so
no image is committed. Writes only under --out, which must be empty or absent.

  python3 tools/build-compat-site.py --out build/compat-site --releases 04.30,04.37,04.42

--releases lists the public product versions (the orbisdesk-NN.NN-<sha> release tags). Local and hardware test builds
use their own numbering (05.xx), which is not comparable with public releases, so the page never tells a visitor to
update to a version that is not a public release. Without --releases, compat/versions.json {"releases": [...]} is read;
with neither, every reported version counts as released.

--covers steam resolves each game's cover on Steam's store (tools/compat_covers.py): the app id a report gives, else
the game's name searched as Big Picture searches a non-Steam game. The page links to Steam's art; nothing is copied.
Without it (the default, and in the tests) every game shows its initials. A name search can find a remake or another
game with the same name (Need for Speed Most Wanted 2005 and 2012), so compat/covers.json, beside the reports on the
compat-data branch, corrects a game by its slug: {"speed2": "none"} for its initials, {"speed2": 12345} for that app,
or {"speed2": "https://cdn2.steamgriddb.com/grid/....png"} for an image of a game Steam does not sell (https, an
allowed host, an image; linked like Steam's art, never copied).

Two different games with the same exe and no Steam app id (speed2.exe: Need for Speed Most Wanted and Underground 2)
are listed apart, each with slug "<exe>-<game name>" (speed2-need-for-speed-most-wanted), and compat/covers.json names
each by that slug; the plain exe slug then corrects neither.
"""
import argparse
import datetime
import json
import re
import shutil
import subprocess
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import compat_covers  # noqa: E402
import compat_report as cr  # noqa: E402

ROOT = Path(__file__).resolve().parents[1]


def name_key(game):
    return re.sub(r'[^a-z0-9]+', '-', game.replace("'", '').lower()).strip('-') or 'game'


def split_shared_exe(games):
    """Reports under one exe slug that name different games (Need for Speed Most Wanted and Underground 2 both run
    speed2.exe) become one game each, slug "<exe>-<name>" (speed2-need-for-speed-most-wanted). A Steam app id slug
    is never split: the app id already names the game. The report files keep their path (compat/reports/<exe>/)."""
    result = {}
    for slug, game in games.items():
        groups = {}
        for report in game['reports']:
            groups.setdefault(name_key(report['game']), []).append(report)
        if slug.startswith('steam-') or len(groups) == 1:
            result[slug] = dict(game, base_slug=slug)
            continue
        for key, reports in groups.items():
            split = '%s-%s' % (slug, key)
            result[split] = {'slug': split, 'reports': reports, 'base_slug': slug, 'shared_exe': True}
            print('game %s: %d report(s) of "%s" share %s with another game' % (split, len(reports),
                                                                             reports[-1]['game'], slug))
    return result


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument('--root', default=str(ROOT), help='repository root holding compat/')
    parser.add_argument('--site', default=str(ROOT / 'site'), help='static page sources')
    parser.add_argument('--out', required=True)
    parser.add_argument('--releases', help='comma-separated public versions, e.g. 04.30,04.42')
    parser.add_argument('--covers', choices=('none', 'steam'), default='none',
                        help='steam: look each game\'s cover up on Steam\'s store (network)')
    args = parser.parse_args(argv)
    root, out = Path(args.root), Path(args.out)
    if out.exists() and any(out.iterdir()) and not (out / 'compat.json').exists():
        raise SystemExit('refusing to write into a non-empty directory that is not a previous site build: %s' % out)
    games, failed = {}, 0
    releases = None
    versions_file = root / 'compat' / 'versions.json'
    if args.releases is not None:
        releases = [v.strip() for v in args.releases.split(',') if v.strip()]
    elif versions_file.exists():
        releases = json.loads(versions_file.read_text(encoding='utf-8')).get('releases')
    for version in releases or []:
        if not isinstance(version, str) or not cr.VERSION_RE.match(version):
            raise SystemExit('release versions must look like 04.42: %r' % (version,))
    reported = set()
    overrides = {}
    covers_file = root / 'compat' / 'covers.json'
    if covers_file.exists():
        overrides = json.loads(covers_file.read_text(encoding='utf-8'))
        for slug, value in (overrides.items() if isinstance(overrides, dict) else [(None, None)]):
            if not isinstance(slug, str) or not (value == 'none' or (isinstance(value, int) and 0 < value < 2 ** 31)
                                                  or (isinstance(value, str) and compat_covers.image_url_ok(value))):
                raise SystemExit('compat/covers.json: "%s": each entry is "<slug>": "none", a Steam app id, or an https '
                                 'image URL (.jpg, .png, .webp) on %s' % (slug, ', '.join(compat_covers.IMAGE_HOSTS)))
    for path in sorted((root / 'compat' / 'reports').glob('*/*.json')):
        try:
            report = json.loads(path.read_text(encoding='utf-8'))
            cr.validate_report(report)
            if path.parent.name != cr.slug(report) or path.stem != str(report['source_issue']):
                raise cr.Invalid('file must be at %s' % cr.report_path('', report).as_posix())
        except (cr.Invalid, ValueError) as error:
            failed += 1
            print('%s: %s' % (path.relative_to(root).as_posix(), str(error).replace('\n', '; ')), file=sys.stderr)
            continue
        game = games.setdefault(cr.slug(report), {'slug': cr.slug(report), 'reports': []})
        game['reports'].append(report)
        reported.add(report['orbisdesk']['version'])
    if failed:
        raise SystemExit('%d invalid report(s)' % failed)
    games = split_shared_exe(games)
    released = sorted(set(releases) if releases else reported, key=cr.version_key)
    latest = released[-1] if released else None
    listing = []
    for game in games.values():
        game['reports'].sort(key=lambda r: (cr.version_key(r['orbisdesk']['version']), r['date'], r['source_issue']))
        newest = game['reports'][-1]
        game.update({'game': newest['game'], 'exe': newest['exe'], 'source': newest['source']})
        apps = [r['steam_app_id'] for r in game['reports'] if r.get('steam_app_id')]
        if apps:
            game['steam_app_id'] = apps[-1]  # the newest report that names one
        # a game split from others with the same exe answers to its own slug only: the shared one named both
        override = overrides.get(game['slug'], None if game.get('shared_exe') else overrides.get(game['base_slug']))
        game.pop('base_slug', None)
        game.pop('shared_exe', None)
        if isinstance(override, str) and override != 'none':  # an image URL: no lookup, no network
            game['cover'] = {'source': 'override', 'url': override}
            print('cover %s: image %s' % (game['slug'], override))
        elif args.covers == 'steam' and override != 'none':
            cover = compat_covers.cover_for(game['game'], override or game.get('steam_app_id'))
            if cover and override:
                cover['source'] = 'override'
            if cover:
                game['cover'] = cover
            print('cover %s: %s' % (game['slug'], '%s app %d' % (cover['source'], cover['app']) if cover else 'initials'))
        listing.append(game)
    listing.sort(key=lambda g: g['game'].lower())
    if out.exists():
        shutil.rmtree(out)
    shutil.copytree(args.site, out)
    subprocess.run([sys.executable, str(ROOT / 'tools' / 'make-app-icon.py'), str(out / 'icon.png')], check=True,
                   stdout=subprocess.DEVNULL)
    data = {'schema': cr.SCHEMA_VERSION, 'generated': datetime.datetime.now(datetime.timezone.utc).strftime('%Y-%m-%d'),
            'latest_version': latest, 'releases': released, 'games': listing}
    (out / 'compat.json').write_text(json.dumps(data, ensure_ascii=False, separators=(',', ':')) + '\n', encoding='utf-8')
    print('compat site: %d game(s), %d report(s), latest %s -> %s'
          % (len(listing), sum(len(g['reports']) for g in listing), latest, out))
    return 0


if __name__ == '__main__':
    raise SystemExit(main())
