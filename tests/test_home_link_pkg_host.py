#!/usr/bin/env python3
# SPDX-License-Identifier: LGPL-3.0-or-later
"""Host test of the console's package generator (native/home_link_pkg.c, docs/HOME_TILES.md), from WSL:
    wsl -d Ubuntu-22.04 -- python3 tests/test_home_link_pkg_host.py
tests/home_link_pkg_host.c is compiled with AddressSanitizer and UndefinedBehaviorSanitizer and packages the
forwarder's files of tools/build-home-forwarder.py (out/home-forwarder/forwarder), as OrbisDesk does on the console,
as tile ORBL00042 with a non-ASCII title. OpenOrbis' PkgTool (Windows .NET, as tools/orbis_package.py runs it) must
validate the package with no failure and give back every file and the right param.sfo; two builds must be identical;
and the same files packaged by tools/orbis_package.py (PkgTool's pkg_build) as ORBL00001 must come out byte for byte
from the generator too. Exits 77 when the forwarder's files or .NET are missing."""
import datetime, pathlib, shutil, struct, subprocess, sys, tempfile

ROOT = pathlib.Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / 'tools'))
import home_link_ids  # noqa: E402

FORWARDER = ROOT / 'out/home-forwarder/forwarder'
PASSCODE = '0' * 32
SKIPPED = {'pkg.gp4', 'package.log', 'sce_sys/param.sfo'}
ENTRIES = {'sce_sys/icon0.png': 'ICON0_PNG'}     # the app's files that are package entries, not in the file system
# clang 14's AddressSanitizer crashes at random before main under the large ASLR of newer kernels (WSL's 6.6)
RUN = ['setarch', 'x86_64', '-R'] if shutil.which('setarch') else []


def skip(why):
    print('SKIP: ' + why)
    sys.exit(77)


def sdk_tool():
    # .deps is in the main checkout, not in a worktree
    for base in (ROOT, *ROOT.parents):
        dll = base / '.deps/sdk/OpenOrbis/PS4Toolchain/bin/windows/PkgTool.Core.dll'
        if dll.is_file():
            return dll
    skip('no .deps/sdk/OpenOrbis/PS4Toolchain/bin/windows/PkgTool.Core.dll here or above ' + str(ROOT))


def pkgtool(dll, *args):
    """PkgTool as tools/orbis_package.py crypto() runs it; returns its output"""
    windows_dotnet = pathlib.Path('/mnt/c/Program Files/dotnet/dotnet.exe')
    if windows_dotnet.is_file():
        win = lambda p: subprocess.check_output(['wslpath', '-w', str(p)], text=True).strip()
        command = [str(windows_dotnet), '--roll-forward', 'Major', win(dll),
                   *[win(a) if isinstance(a, pathlib.Path) else a for a in args]]
    elif shutil.which('dotnet'):
        command = ['dotnet', '--roll-forward', 'Major', str(dll), *map(str, args)]
    else:
        skip('no .NET to run PkgTool')
    result = subprocess.run(command, capture_output=True)
    output = (result.stdout + result.stderr).decode('utf-8', 'replace')
    if result.returncode:
        raise SystemExit('PkgTool %s failed (%d):\n%s' % (args[0], result.returncode, output))
    return output


def sfo_fields(data):
    """param.sfo as {name: value}"""
    assert data[:4] == b'\0PSF', 'not an SFO'
    keys, values, count = struct.unpack_from('<III', data, 8)
    fields = {}
    for i in range(count):
        key, kind, length, _, offset = struct.unpack_from('<HHIII', data, 0x14 + 0x10 * i)
        name = data[keys + key:data.index(b'\0', keys + key)].decode('ascii')
        raw = data[values + offset:values + offset + length]
        fields[name] = struct.unpack('<I', raw)[0] if kind == 0x404 else raw.rstrip(b'\0').decode('utf-8')
    return fields


def entry(pkg, entry_id):
    """an unencrypted entry's bytes, from the package's table of entries"""
    count, table = struct.unpack_from('>I', pkg, 0x10)[0], struct.unpack_from('>I', pkg, 0x18)[0]
    for i in range(count):
        ident, _, flags, _, offset, size = struct.unpack_from('>6I', pkg, table + 32 * i)
        if ident == entry_id:
            assert not flags & 0x80000000
            return pkg[offset:offset + size]
    raise SystemExit('no entry %#x' % entry_id)


if not (FORWARDER / 'eboot.bin').is_file():
    skip('%s is missing (run tools/build-home-forwarder.py)' % FORWARDER.relative_to(ROOT))
dll = sdk_tool()
SDK_ROOT = dll.parents[6]   # the checkout whose .deps has the SDK

(ROOT / 'build').mkdir(exist_ok=True)
work = pathlib.Path(tempfile.mkdtemp(prefix='home-link-pkg-test-', dir=ROOT / 'build'))   # PkgTool runs on Windows
try:
    # the tile's files as OrbisDesk packages them (native/home_link_manager.c generate_package), packaged by PkgTool
    # first: tools/orbis_package.py writes param.sfo, pkg.gp4 and its log next to them, and the reference package
    APP = work / 'app'
    for source in sorted(FORWARDER.rglob('*')):
        if source.is_file():
            target = APP / source.relative_to(FORWARDER)
            target.parent.mkdir(parents=True, exist_ok=True)
            shutil.copyfile(source, target)
    (APP / 'home-link-tile.txt').write_text(home_link_ids.tile_id(1) + '\n')
    from orbis_package import package_app  # noqa: E402
    REFERENCE = package_app(SDK_ROOT, APP, work / 'reference', 'OrbisDesk Link 1', home_link_ids.tile_id(1),
                            home_link_ids.content_id(home_link_ids.tile_id(1)), icon=FORWARDER / 'sce_sys/icon0.png')
    inputs = {p.relative_to(APP).as_posix(): p.read_bytes() for p in sorted(APP.rglob('*')) if p.is_file()}
    inputs = {k: v for k, v in inputs.items() if k not in SKIPPED}

    host = work / 'home_link_pkg_host'
    subprocess.run(['clang', '-g', '-O1', '-std=c99', '-Wall', '-Wextra', '-Werror', '-fsanitize=address,undefined',
                    '-fno-sanitize-recover=all', '-I', str(ROOT / 'native'), str(ROOT / 'tests/home_link_pkg_host.c'),
                    str(ROOT / 'native/home_link_pkg.c'), '-o', str(host)], check=True)

    tile = home_link_ids.tile_id(42)
    content = home_link_ids.content_id(tile)
    title = 'Need for Speed\u2122 Most Wanted \u2014 \u00c9dition sp\u00e9ciale'
    first, second = work / 'first.pkg', work / 'second.pkg'
    for out in (first, second):
        subprocess.run([*RUN, str(host), str(APP), str(out), tile, content, title], check=True)
    package = first.read_bytes()
    assert package == second.read_bytes(), 'two builds with the same parameters differ'
    assert not list(work.glob('*.tmp')), 'a .tmp file was left behind'
    refused = subprocess.run([*RUN, str(host), str(APP), str(work / 'refused.pkg'), home_link_ids.tile_id(43), content, title],
                             capture_output=True, text=True)
    assert refused.returncode == 1 and 'content ID does not hold the title ID' in refused.stderr, refused.stderr
    assert not (work / 'refused.pkg').exists() and not list(work.glob('*.tmp')), 'a refused package left a file'

    report = pkgtool(dll, 'pkg_validate', first)
    checks = [line for line in report.splitlines() if line.startswith('[')]
    bad = [line for line in report.splitlines() if line.strip() and not line.startswith('[OK]')]
    if not checks or bad:
        raise SystemExit('pkg_validate:\n' + report)
    print('pkg_validate: %d checks OK' % len(checks))

    extracted = work / 'extracted'
    pkgtool(dll, 'pkg_extract', '--passcode', PASSCODE, first, extracted)
    uroot = extracted / 'uroot'
    got = {p.relative_to(uroot).as_posix(): p.read_bytes() for p in uroot.rglob('*') if p.is_file()}
    expected = {k: v for k, v in inputs.items() if k not in ENTRIES}
    for name, data in expected.items():
        assert got.get(name) == data, 'extracted %s differs' % name
    assert len(got.get('sce_sys/keystone', b'')) == 96, 'no keystone'
    extra = set(got) - set(expected) - {'sce_sys/keystone'}
    assert not extra, 'unexpected files: %s' % sorted(extra)

    listing = pkgtool(dll, 'pkg_listentries', first).splitlines()
    index = {line.split()[-1]: line.split()[3] for line in listing[1:] if line.split()}
    sfo = work / 'param.sfo'
    pkgtool(dll, 'pkg_extractentry', '--passcode', PASSCODE, first, index['PARAM_SFO'], sfo)
    fields = sfo_fields(sfo.read_bytes())
    want = {'TITLE': title, 'TITLE_ID': tile, 'CONTENT_ID': content, 'CATEGORY': 'gd', 'APP_TYPE': 1,
            'APP_VER': '01.00', 'VERSION': '01.00', 'PUBTOOLVER': 0x02890000}
    for name, value in want.items():
        assert fields.get(name) == value, '%s is %r, not %r' % (name, fields.get(name), value)
    for path, name in ENTRIES.items():
        if path in inputs:
            out = work / (name + '.bin')
            pkgtool(dll, 'pkg_extractentry', '--passcode', PASSCODE, first, index[name], out)
            assert out.read_bytes() == inputs[path], 'entry %s differs from %s' % (name, path)
    print('extracted: %d files identical, keystone, param.sfo and %d entries right' % (len(expected), len(ENTRIES)))

    # PkgTool's own package of the same files: the same bytes, given its c_date and the file system's time (PkgTool
    # reads the gp4's volume_ts in the PC's time zone)
    if REFERENCE.is_file():
        ref = REFERENCE.read_bytes()
        ref_fields = sfo_fields(entry(ref, 0x1000))
        c_date = ref_fields['PUBTOOLINFO'].split(',')[0].split('=')[1]
        pfs = struct.unpack_from('>Q', ref, 0x410)[0]
        stamp = datetime.datetime.fromtimestamp(struct.unpack_from('<q', ref, pfs + 0x68)[0], datetime.timezone.utc)
        if stamp.strftime('%Y%m%d') != c_date:     # hlp_params has one date for both
            print('OK (not compared with PkgTool\'s package: its c_date and file times are on different days)')
            sys.exit(0)
        mine = work / 'reference.pkg'
        subprocess.run([*RUN, str(host), str(APP), str(mine), ref_fields['TITLE_ID'], ref_fields['CONTENT_ID'],
                        ref_fields['TITLE'], c_date, stamp.strftime('%H%M%S')], check=True)
        if mine.read_bytes() != ref:
            raise SystemExit('the package of the forwarder\'s files differs from PkgTool\'s')
        print('identical to PkgTool\'s package of the same files')
    else:
        raise SystemExit('PkgTool made no package')
    print('OK')
finally:
    shutil.rmtree(work, ignore_errors=True)
