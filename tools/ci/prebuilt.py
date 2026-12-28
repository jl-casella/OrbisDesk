#!/usr/bin/env python3
"""Prebuilt dependency blocks published as GitHub Release assets and pinned by prebuilt-blocks.lock.json.

The lock is the trust anchor: it is committed through a reviewed PR and names, per block, the input key,
the release tag and the SHA-256/size of the sealed manifest and of every payload part. A product build
places an asset in .deps/product-cache/<block> only when the lock's key equals the key it computed and
every hash matches; product_cache.restore then verifies the bundle exactly as for an actions/cache hit.
Anything else (no entry, other key, download error, hash mismatch) leaves the block to be built.
`cleanup` removes old published blocks that no current lock names; it only lists them without --delete.
"""
import argparse
import base64
from datetime import datetime, timedelta, timezone
import json
import os
from pathlib import Path
import re
import shutil
import subprocess
import tempfile
from urllib.parse import quote
from common import ROOT, RESULTS, revision, sha, write_json
import product_cache

LOCK = ROOT / 'prebuilt-blocks.lock.json'
ASSETS = RESULTS / 'prebuilt'
PART_BYTES = 1900 * 1024 * 1024   # GitHub limits each release asset to 2 GiB
HEX64 = re.compile(r'[0-9a-f]{64}')
# The only releases and tags `cleanup` may touch: exactly the form that `publish` creates.
BLOCK_TAG = re.compile(r'prebuilt-(?:' + '|'.join(product_cache.BLOCKS) + r')-[0-9a-f]{16}-[0-9]+')
# As long as the workflow keeps its lock fragments: until then the lock of a new block can still be proposed.
CLEANUP_MIN_AGE = timedelta(days=7)
ASSET_NAME = re.compile(r'(graphics|wine)-[0-9a-f]{16}\.(manifest\.json|payload\.tar\.gz\.part[0-9]{3})')


def empty_lock():
    return {'schema_version': 1, 'blocks': {}}


def validate_entry(block, entry):
    if block not in product_cache.BLOCKS:
        raise ValueError('Unknown prebuilt block: ' + block)
    key = entry.get('key', '')
    if not HEX64.fullmatch(key):
        raise ValueError('Invalid prebuilt key: ' + block)
    if not re.fullmatch(r'prebuilt-' + block + '-' + key[:16] + r'-[0-9]+', entry.get('tag', '')):
        raise ValueError('Prebuilt tag does not name its block and key: ' + block)
    if not re.fullmatch(r'[\w.-]+/[\w.-]+', entry.get('repository', '')):
        raise ValueError('Invalid prebuilt repository: ' + block)
    files = [entry['manifest'], *entry['payload']['parts']]
    if not entry['payload']['parts'] or not HEX64.fullmatch(entry['payload'].get('sha256', '')):
        raise ValueError('Invalid prebuilt payload: ' + block)
    for item in files:
        if (not ASSET_NAME.fullmatch(item.get('name', '')) or not item['name'].startswith(block + '-' + key[:16]) or
                not HEX64.fullmatch(item.get('sha256', '')) or not isinstance(item.get('size'), int) or item['size'] <= 0):
            raise ValueError('Invalid prebuilt asset record: ' + block)
    names = [part['name'] for part in entry['payload']['parts']]
    if names != [f'{block}-{key[:16]}.payload.tar.gz.part{n:03}' for n in range(len(names))]:
        raise ValueError('Prebuilt payload parts are not consecutive: ' + block)
    if sum(part['size'] for part in entry['payload']['parts']) != entry['payload'].get('size'):
        raise ValueError('Prebuilt payload size differs from its parts: ' + block)
    return entry


def load_lock(path=None):
    path = path or LOCK
    if not path.is_file():
        return empty_lock()
    return parse_lock(path.read_text())


def parse_lock(text):
    lock = json.loads(text)
    if lock.get('schema_version') != 1 or not isinstance(lock.get('blocks'), dict):
        raise ValueError('Unsupported prebuilt lock')
    for block, entry in lock['blocks'].items():
        validate_entry(block, entry)
    return lock


def download_asset(repository, tag, name, directory):
    """One release asset through the GitHub CLI (public and private repositories alike)."""
    subprocess.run(['gh', 'release', 'download', tag, '--repo', repository, '--pattern', name,
                    '--dir', str(directory)], check=True, timeout=3600)
    path = directory / name
    if path.is_symlink() or not path.is_file():
        raise ValueError('Prebuilt asset was not downloaded: ' + name)
    return path


def checked(path, record):
    if path.stat().st_size != record['size'] or sha(path) != record['sha256']:
        raise ValueError('Prebuilt asset hash or size differs from the lock: ' + record['name'])
    return path


def fetch(block, key_record, bundle, lock_path=None):
    """Place the locked asset of `block` as a sealed bundle when, and only when, it matches `key_record`."""
    status = {'fetched': False, 'computed_key': key_record['key']}
    try:
        entry = load_lock(lock_path)['blocks'].get(block)
    except (ValueError, KeyError, TypeError) as exc:
        return dict(status, reason='invalid lock: ' + str(exc))
    if not entry:
        return dict(status, reason='no lock entry')
    status.update(lock_key=entry['key'], tag=entry['tag'])
    if entry['key'] != key_record['key']:
        # The block's inputs changed since it was published: never use a stale asset.
        return dict(status, reason='key mismatch')
    product_cache.unlinked_location(bundle)
    if bundle.exists() or bundle.is_symlink():
        return dict(status, reason='bundle destination already exists')
    bundle.parent.mkdir(parents=True, exist_ok=True)
    try:
        product_cache.require_disk_space(bundle.parent, entry['payload']['size'] + PART_BYTES, 'fetch prebuilt block')
        with tempfile.TemporaryDirectory(prefix='.prebuilt-' + block + '-', dir=bundle.parent) as temporary:
            stage = Path(temporary)
            downloads = stage / 'downloads'
            downloads.mkdir()
            sealed = stage / 'bundle'
            sealed.mkdir()
            manifest = checked(download_asset(entry['repository'], entry['tag'], entry['manifest']['name'], downloads),
                               entry['manifest'])
            shutil.move(str(manifest), str(sealed / 'manifest.json'))
            # Join part by part so the peak is one payload plus one part.
            with (sealed / 'payload.tar.gz').open('wb') as payload:
                for record in entry['payload']['parts']:
                    part = checked(download_asset(entry['repository'], entry['tag'], record['name'], downloads), record)
                    with part.open('rb') as source:
                        shutil.copyfileobj(source, payload, 1024 * 1024)
                    part.unlink()
            if sha(sealed / 'payload.tar.gz') != entry['payload']['sha256']:
                raise ValueError('Joined prebuilt payload differs from the lock')
            downloads.rmdir()
            sealed_manifest = product_cache.verify_bundle(sealed, key_record)
            if sealed_manifest['payload_sha256'] != entry['payload']['sha256']:
                raise ValueError('Prebuilt manifest names another payload')
            sealed.rename(bundle)
    except (ValueError, OSError, subprocess.SubprocessError, KeyError) as exc:
        if bundle.exists() and not bundle.is_symlink():
            shutil.rmtree(bundle)
        print('Prebuilt ' + block + ' rejected; building it instead: ' + str(exc), flush=True)
        return dict(status, reason='rejected: ' + str(exc))
    return dict(status, fetched=True, reason='lock key and hashes match',
                producer_sha=sealed_manifest['producer_sha'], producer_run_id=sealed_manifest['run_id'])


def split_payload(payload, directory, stem):
    parts = []
    with payload.open('rb') as stream:
        number = 0
        while True:
            data = stream.read(min(PART_BYTES, 1024 * 1024))
            if not data:
                break
            path = directory / f'{stem}.payload.tar.gz.part{number:03}'
            with path.open('wb') as part:
                part.write(data)
                remaining = PART_BYTES - len(data)
                while remaining:
                    chunk = stream.read(min(1024 * 1024, remaining))
                    if not chunk:
                        break
                    part.write(chunk)
                    remaining -= len(chunk)
            parts.append({'name': path.name, 'sha256': sha(path), 'size': path.stat().st_size})
            number += 1
    return parts


def api(endpoint, method='GET', payload=None):
    command = ['gh', 'api', '--method', method, endpoint]
    data = None
    if payload is not None:
        command += ['--input', '-']
        data = json.dumps(payload)
    return json.loads(subprocess.check_output(command, input=data, text=True))


def publish(block):
    """Upload a block sealed in this run to a new prerelease and write its lock fragment."""
    repository = os.environ['GITHUB_REPOSITORY']
    run_id = os.environ['GITHUB_RUN_ID']
    source = os.environ['GITHUB_SHA']
    if not re.fullmatch(r'[\w.-]+/[\w.-]+', repository) or not run_id.isdigit() or revision() != source:
        raise ValueError('Publish only from the checked-out workflow revision')
    key_record = json.loads(product_cache.INPUTS.read_text())[block]
    bundle = product_cache.BASE / block
    manifest = product_cache.verify_bundle(bundle, key_record)
    if manifest['run_id'] != run_id or manifest['run_attempt'] != os.environ.get('GITHUB_RUN_ATTEMPT'):
        raise ValueError('Only a block sealed by this run is published')
    product_cache.validate_outputs(block)
    stem = block + '-' + key_record['key'][:16]
    tag = 'prebuilt-' + stem + '-' + run_id
    directory = ASSETS / block
    if directory.exists():
        shutil.rmtree(directory)
    directory.mkdir(parents=True)
    shutil.copyfile(bundle / 'manifest.json', directory / (stem + '.manifest.json'))
    parts = split_payload(bundle / 'payload.tar.gz', directory, stem)
    entry = validate_entry(block, {
        'key': key_record['key'], 'repository': repository, 'tag': tag,
        'producer_sha': manifest['producer_sha'], 'run_id': run_id,
        'manifest': {'name': stem + '.manifest.json', 'sha256': sha(directory / (stem + '.manifest.json')),
                     'size': (directory / (stem + '.manifest.json')).stat().st_size},
        'payload': {'sha256': manifest['payload_sha256'], 'size': sum(p['size'] for p in parts), 'parts': parts}})
    files = {entry['manifest']['name']: entry['manifest']['sha256'], **{p['name']: p['sha256'] for p in parts}}
    # A new tag for every run: existing tags and published releases are never moved or overwritten.
    api(f'repos/{repository}/git/refs', 'POST', {'ref': 'refs/tags/' + tag, 'sha': source})
    release = api(f'repos/{repository}/releases', 'POST', {
        'tag_name': tag, 'target_commitish': source, 'name': f'Prebuilt {block} block {key_record["key"][:16]}',
        'body': (f'Sealed `{block}` dependency block for OrbisDesk product builds (input key `{key_record["key"]}`, '
                 f'source `{source}`, run {run_id}). Not a product release: consumed only through '
                 '`prebuilt-blocks.lock.json`, which pins every asset by SHA-256.'),
        'draft': True, 'prerelease': True, 'make_latest': 'false'})
    subprocess.run(['gh', 'release', 'upload', tag, *map(str, sorted(directory.iterdir())), '--repo', repository],
                   check=True)
    remote = api(f'repos/{repository}/releases/{release["id"]}')
    if {a['name'] for a in remote['assets']} != set(files):
        raise ValueError('Remote prebuilt asset inventory differs')
    for asset in remote['assets']:
        if asset.get('digest') != 'sha256:' + files[asset['name']]:
            raise ValueError('Remote prebuilt digest differs: ' + asset['name'])
    release = api(f'repos/{repository}/releases/{release["id"]}', 'PATCH', {'draft': False, 'make_latest': 'false'})
    for part in entry['payload']['parts'] + [entry['manifest']]:
        part['url'] = f'https://github.com/{repository}/releases/download/{quote(tag)}/{quote(part["name"])}'
    write_json(ASSETS / (block + '.lock-fragment.json'), {block: entry})
    shutil.rmtree(directory)
    print(release['html_url'], flush=True)


def api_list(endpoint):
    """Every item of a paginated listing; a page that fails or is not a list fails the whole listing."""
    pages = json.loads(subprocess.check_output(['gh', 'api', '--paginate', '--slurp', endpoint], text=True))
    if not isinstance(pages, list) or not pages or not all(isinstance(page, list) for page in pages):
        raise ValueError('Unexpected GitHub listing: ' + endpoint)
    return [item for page in pages for item in page]


def api_delete(endpoint):
    subprocess.run(['gh', 'api', '--method', 'DELETE', endpoint], check=True, stdout=subprocess.DEVNULL)


def locked_tags(repository, commit, required):
    """Tags named by the lock at `commit`. Only a complete root tree proves that a commit has no lock (a PR
    branch older than the lock); any other doubt raises."""
    tree = api(f'repos/{repository}/git/trees/{commit}')
    if tree['truncated']:
        raise ValueError('Incomplete tree of ' + commit)
    blobs = [item['sha'] for item in tree['tree'] if item['path'] == LOCK.name]
    if not blobs:
        if required:
            raise ValueError(f'{LOCK.name} is missing at {commit}')
        return set()
    blob = api(f'repos/{repository}/git/blobs/{blobs[0]}')
    if blob['encoding'] != 'base64':
        raise ValueError('Unexpected lock encoding at ' + commit)
    return {entry['tag'] for entry in parse_lock(base64.b64decode(blob['content']).decode())['blocks'].values()}


def tags_in_use(repository):
    """{tag: [where it is named]} over open PRs, prebuilt-lock/* branches, dev and main.

    In the order a lock travels, so that one merged while this runs is still seen in one of them."""
    used = {}

    def add(place, commit, required=False):
        try:
            tags = locked_tags(repository, commit, required)
        except (ValueError, KeyError, TypeError, AttributeError) as exc:
            raise ValueError(f'Cannot read the prebuilt lock of {place}: {exc!r}') from exc
        for tag in tags:
            used.setdefault(tag, []).append(place)

    for pull in api_list(f'repos/{repository}/pulls?state=open&per_page=100'):
        add(f'PR {pull["number"]}', pull['head']['sha'])
    for ref in api_list(f'repos/{repository}/git/matching-refs/heads/prebuilt-lock/?per_page=100'):
        add(ref['ref'].removeprefix('refs/heads/'), ref['object']['sha'], required=True)
    for branch in ('dev', 'main'):
        add(branch, api(f'repos/{repository}/git/ref/heads/{branch}')['object']['sha'], required=True)
    return used


def cleanup(repository, delete=False, now=None):
    """Delete the published blocks that no lock in use names and that are older than CLEANUP_MIN_AGE.

    Everything is read before the first deletion, and any read error propagates: nothing is deleted then."""
    if not re.fullmatch(r'[\w.-]+/[\w.-]+', repository):
        raise ValueError('Invalid repository: ' + repository)
    now = now or datetime.now(timezone.utc)
    releases = [release for release in api_list(f'repos/{repository}/releases?per_page=100')
                if BLOCK_TAG.fullmatch(release['tag_name'])]
    used = tags_in_use(repository)
    unused = []
    for release in sorted(releases, key=lambda item: item['tag_name']):
        tag = release['tag_name']
        if tag in used:
            reason = 'named by ' + ', '.join(used[tag])
        elif release['draft']:
            # Being uploaded, or left by a failed publication. A draft has no publication date, and
            # created_at is its commit's date, so its age is unknown.
            reason = 'draft'
        else:
            # published_at, not created_at: the latter is the date of the commit, which can be much older.
            age = now - datetime.fromisoformat(release['published_at'].replace('Z', '+00:00'))
            if age >= CLEANUP_MIN_AGE:
                unused.append((release['id'], tag))
                print(f'unused {tag} (published {age.days} days ago)', flush=True)
                continue
            reason = f'published {age.days} days ago, minimum {CLEANUP_MIN_AGE.days}'
        print(f'keep   {tag} ({reason})', flush=True)
    if not delete:
        print(f'Dry run: {len(unused)} of {len(releases)} prebuilt releases would be deleted.', flush=True)
        return [tag for _, tag in unused]
    for identifier, tag in unused:
        # The release first: deleting its tag first would turn it into a draft.
        api_delete(f'repos/{repository}/releases/{identifier}')
        print('deleted release ' + tag, flush=True)
        api_delete(f'repos/{repository}/git/refs/tags/{tag}')
        print('deleted tag     ' + tag, flush=True)
    print(f'Deleted {len(unused)} of {len(releases)} prebuilt releases.', flush=True)
    return [tag for _, tag in unused]


def merge(fragments, lock_path=None):
    lock_path = lock_path or LOCK
    lock = load_lock(lock_path)
    for path in fragments:
        for block, entry in json.loads(Path(path).read_text()).items():
            lock['blocks'][block] = validate_entry(block, entry)
    lock['blocks'] = dict(sorted(lock['blocks'].items()))
    write_json(lock_path, lock)
    return lock


def plan(block, force=False):
    keys = product_cache.make_keys()
    entry = load_lock()['blocks'].get(block)
    needed = force or not entry or entry['key'] != keys[block]['key']
    product_cache.output('needed', needed)
    print(json.dumps({'block': block, 'computed_key': keys[block]['key'],
                      'lock_key': entry['key'] if entry else None, 'needed': needed}), flush=True)
    return needed


def main(argv=None):
    parser = argparse.ArgumentParser()
    commands = parser.add_subparsers(dest='action', required=True)
    planned = commands.add_parser('plan')
    planned.add_argument('--block', choices=product_cache.BLOCKS, required=True)
    planned.add_argument('--force', action='store_true')
    published = commands.add_parser('publish')
    published.add_argument('--block', choices=product_cache.BLOCKS, required=True)
    merged = commands.add_parser('merge')
    merged.add_argument('fragments', nargs='+')
    cleaned = commands.add_parser('cleanup')
    cleaned.add_argument('--repository', default=os.environ.get('GITHUB_REPOSITORY', ''),
                         help='owner/name (default: GITHUB_REPOSITORY)')
    cleaned.add_argument('--delete', action='store_true', help='delete them; without it they are only listed')
    args = parser.parse_args(argv)
    if args.action == 'plan':
        plan(args.block, args.force)
    elif args.action == 'publish':
        publish(args.block)
    elif args.action == 'cleanup':
        cleanup(args.repository, args.delete)
    else:
        merge(args.fragments)


if __name__ == '__main__':
    main()
