#!/usr/bin/env python3
# SPDX-License-Identifier: LGPL-2.1-or-later
"""PS4 Home-screen tiles (docs/HOME_TILES.md): the forwarder's files OrbisDesk.pkg carries, from which OrbisDesk
makes each tile's package on the console (native/home_link_pkg.c).

native/home_link_forwarder.c is compiled and linked once, with the probes' flags and link script
(tools/build-disc-probe.py). It may import only what a running eboot already imports: the newest
build/wine-hardware-w*/wine.elf or H001B's hardware.elf, or the ELFs given with --proven-from.

The files are the eboot, the SDK sample's sce_module and sce_sys/about files every package of
tools/orbis_package.py carries, and OrbisDesk's icon0.png as the picture of a game that has none. They are written
to out/home-forwarder/forwarder/, with manifest.json; tools/build-wine-hardware.py bundles them at
/app0/home-links/forwarder/ when the manifest is there. param.sfo (the game's name, the tile's title and content IDs),
the game's icon0.png and home-link-tile.txt are made per tile on the console. Up to 05.31 this builder also made
ready-made packages ORBL00001-4 with a generic name; tiles installed from them still open and can be removed.

Run in WSL like the other builders:
    python3 tools/build-home-forwarder.py [--check] [--proven-from ELF ...]
--check stops after the link and the import check (no packages). --proven-imports adds a list of imports a tile has
already run on the console (tools/home-forwarder-proven-imports.txt); build-wine-hardware.py --home-forwarder build
gives it with this build's own wine.elf, for a clean workspace."""
import argparse, hashlib, json, os, pathlib, shutil, subprocess, sys

ROOT = pathlib.Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / 'tools'))
import home_link_ids  # noqa: E402

sdk = ROOT / '.deps/sdk/OpenOrbis/PS4Toolchain'
parser = argparse.ArgumentParser()
parser.add_argument('--check', action='store_true')
parser.add_argument('--proven-from', nargs='*', type=pathlib.Path, default=None,
                    help='ELFs whose imports the forwarder may use (default: the newest wine.elf and hardware.elf)')
parser.add_argument('--proven-imports', type=pathlib.Path, default=None,
                    help='a list of imports already run by a tile on the console (tools/home-forwarder-proven-imports.txt), '
                         'taken beside --proven-from')
parser.add_argument('--icon', type=pathlib.Path, default=None,
                    help="the picture of a game without one (default: OrbisDesk's, out/app-icon/icon0.png)")
args = parser.parse_args()
icon = args.icon or ROOT / 'out/app-icon/icon0.png'
if not args.check and not icon.is_file():
    parser.error('no icon at %s (run tools/make-app-icon.py, or give --icon)' % icon)

work = ROOT / 'build/home-forwarder'
out = ROOT / 'out/home-forwarder'
shutil.rmtree(work, ignore_errors=True)
work.mkdir(parents=True)
shutil.rmtree(out, ignore_errors=True)
out.mkdir(parents=True)
env = dict(os.environ, OO_PS4_TOOLCHAIN=str(sdk))


def run(command, cwd=work):
    with (work / 'build.log').open('a') as log:
        log.write('+ ' + ' '.join(map(str, command)) + '\n')
        log.flush()
        subprocess.run(list(map(str, command)), cwd=cwd, env=env, stdout=log, stderr=subprocess.STDOUT, check=True)


def sha(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()


def imports(elf):
    listing = subprocess.run(['llvm-nm-14', '--undefined-only', str(elf)], capture_output=True, text=True, check=True).stdout
    return {line.split()[-1] for line in listing.splitlines() if line.strip()}


if args.proven_from:
    proven_from = args.proven_from
else:
    wine_elves = sorted(ROOT.glob('build/wine-hardware-w*/wine.elf'), key=lambda p: p.stat().st_mtime)
    if not wine_elves:
        raise SystemExit('no build/wine-hardware-w*/wine.elf to take the proven imports from (or give --proven-from)')
    proven_from = [wine_elves[-1], ROOT / 'build/hardware-h001b/hardware.elf']
proven = set().union(*(imports(p) for p in proven_from))
if args.proven_imports:
    proven |= {line.strip() for line in args.proven_imports.read_text().splitlines()
               if line.strip() and not line.startswith('#')}
    proven_from = [*proven_from, args.proven_imports]

source = ROOT / 'native/home_link_forwarder.c'
flags = ['--target=x86_64-pc-freebsd12-elf', '-fPIC', '-march=btver2', '-O2', '-g', '-Wall', '-Wextra', '-Werror',
         '-isysroot', sdk, '-isystem', sdk / 'include', '-I' + str(ROOT / 'native'),
         '-ffile-prefix-map=%s=.' % ROOT]
obj = work / 'home_link_forwarder.o'
elf = work / 'home_link_forwarder.elf'
run(['clang', *flags, '-c', source, '-o', obj])
run(['ld.lld', '-pie', '--no-undefined', '--eh-frame-hdr', '--script', sdk / 'link.x', '-o', elf, obj,
     sdk / 'lib/crt1.o', '-L', sdk / 'lib', '-lc', '-lkernel'])
unproven = sorted(imports(elf) - proven)
if unproven:
    raise SystemExit('home_link_forwarder.elf imports what no running eboot imports: ' + ', '.join(unproven))
report = {'check': 'ok', 'elf_sha256': sha(elf), 'imports': sorted(imports(elf)),
          'imports_proven_from': [str(p) for p in proven_from]}
if args.check:
    print(json.dumps(report))
    raise SystemExit(0)

eboot = work / 'eboot.bin'
run([sdk / 'bin/linux/create-fself', '-in=' + str(elf), '-out=' + str(elf.with_suffix('.oelf')),
     '--eboot', eboot, '--paid', '0x3800000000000011'])
# the package's own files (native/home_link_manager.c hl_forwarder_files): the same ones tools/orbis_package.py puts
# in every package; param.sfo, the game's icon0.png and home-link-tile.txt are made per tile on the console
sample = sdk / 'samples/hello_world'
generator = out / 'forwarder'
generator_files = {}
for name, origin in (('eboot.bin', eboot), ('sce_module/libc.prx', sample / 'sce_module/libc.prx'),
                     ('sce_module/libSceFios2.prx', sample / 'sce_module/libSceFios2.prx'),
                     ('sce_sys/about/right.sprx', sample / 'sce_sys/about/right.sprx'), ('sce_sys/icon0.png', icon)):
    target = generator / name
    target.parent.mkdir(parents=True, exist_ok=True)
    shutil.copyfile(origin, target)
    generator_files[name] = {'path': str(target.relative_to(ROOT)), 'sha256': sha(target), 'bytes': target.stat().st_size}
manifest = {'orbisdesk_title_id': home_link_ids.ORBISDESK_TITLE, 'eboot_sha256': sha(eboot), 'icon_sha256': sha(icon),
            'source_sha256': sha(source), 'header_sha256': sha(ROOT / 'native/home_link.h'),
            'imports': report['imports'], 'imports_proven_from': report['imports_proven_from'],
            'generator_files': generator_files, 'hardware_status': 'pending'}
(out / 'manifest.json').write_text(json.dumps(manifest, indent=1))
print(json.dumps({k: manifest[k] for k in ('eboot_sha256', 'imports')} | {'files': sorted(generator_files)}))
