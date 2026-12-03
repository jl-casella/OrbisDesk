#!/usr/bin/env python3
"""Preserve a verified product candidate on the runner's private NFS volume."""
import hashlib
import json
import os
from pathlib import Path
import re
import shutil
import sys

ROOT = Path(__file__).resolve().parents[2]


def digest(path):
    value = hashlib.sha256()
    with path.open('rb') as stream:
        for block in iter(lambda: stream.read(1024 * 1024), b''):
            value.update(block)
    return value.hexdigest()


def publish(source, cache, run_id, attempt, source_sha):
    source, cache = Path(source), Path(cache)
    if source.is_symlink() or not source.is_dir():
        raise ValueError('Product output must be a real directory: ' + str(source))
    if cache.is_symlink() or not cache.is_dir() or not cache.is_absolute():
        raise ValueError('NFS cache must be an existing real absolute directory: ' + str(cache))
    if not run_id.isdigit() or not attempt.isdigit():
        raise ValueError('GitHub run id and attempt must be decimal numbers')
    if not re.fullmatch(r'[0-9a-fA-F]{40}', source_sha):
        raise ValueError('GITHUB_SHA must be a 40-digit commit id')

    files = []
    for path in sorted(source.rglob('*')):
        if path.is_symlink():
            raise ValueError('Product output contains a symlink: ' + str(path))
        if path.is_file():
            files.append(path)
        elif not path.is_dir():
            raise ValueError('Product output contains a non-regular file: ' + str(path))
    if not any(path.name == 'OrbisDesk.pkg' for path in files):
        raise ValueError('Product output does not contain OrbisDesk.pkg')

    candidates = cache / 'candidates'
    if candidates.is_symlink():
        raise ValueError('NFS candidate directory must not be a symlink')
    candidates.mkdir(exist_ok=True)
    destination = candidates / (run_id + '-' + attempt)
    temporary = candidates / ('.' + run_id + '-' + attempt + '.incoming-' + str(os.getpid()))
    if destination.exists() or destination.is_symlink() or temporary.exists() or temporary.is_symlink():
        raise FileExistsError('Refusing to overwrite an NFS candidate: ' + str(destination))

    temporary.mkdir()
    try:
        records = []
        for path in files:
            relative = path.relative_to(source)
            target = temporary / relative
            target.parent.mkdir(parents=True, exist_ok=True)
            shutil.copyfile(path, target)
            size = target.stat().st_size
            source_hash, target_hash = digest(path), digest(target)
            if source_hash != target_hash:
                raise IOError('NFS candidate copy failed SHA-256 verification: ' + relative.as_posix())
            records.append({'path': relative.as_posix(), 'bytes': size, 'sha256': target_hash})

        manifest = {
            'schema_version': 1,
            'run_id': run_id,
            'run_attempt': attempt,
            'source_sha': source_sha.lower(),
            'files': records,
        }
        (temporary / 'candidate.json').write_text(json.dumps(manifest, indent=2) + '\n')
        os.rename(temporary, destination)
    except BaseException:
        shutil.rmtree(temporary, ignore_errors=True)
        raise
    return destination, manifest


def main():
    cache = os.environ.get('ORBISDESK_NFS_CACHE')
    if not cache:
        raise ValueError('ORBISDESK_NFS_CACHE is required')
    destination, manifest = publish(
        ROOT / 'out/release', cache,
        os.environ.get('GITHUB_RUN_ID', ''), os.environ.get('GITHUB_RUN_ATTEMPT', ''),
        os.environ.get('GITHUB_SHA', ''),
    )
    print('NFS candidate: ' + str(destination), flush=True)
    print('NFS candidate files: ' + str(len(manifest['files'])), flush=True)
    output = os.environ.get('GITHUB_OUTPUT')
    if output:
        with open(output, 'a') as stream:
            stream.write('nfs_candidate=' + str(destination) + '\n')


if __name__ == '__main__':
    try:
        main()
    except (OSError, ValueError) as error:
        print('NFS candidate preservation failed: ' + str(error), file=sys.stderr)
        sys.exit(1)
