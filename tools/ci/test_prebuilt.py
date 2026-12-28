"""Prebuilt release blocks: lock/key matching, hash rejection and restoring the Wine block's prefix.

No network: the release download is replaced by a copy from a local "release" directory holding
assets made by the real seal and split functions.
"""
import base64
import contextlib
from datetime import datetime, timedelta, timezone
import io
import json
import os
from pathlib import Path
import shutil
import subprocess
import tempfile
import unittest
from unittest.mock import patch
import prebuilt
import product_cache as cache

KEY = 'a' * 64


@unittest.skipUnless(os.name == 'posix', 'Product snapshots preserve POSIX build metadata')
class PrebuiltTests(unittest.TestCase):
    def setUp(self):
        temporary = tempfile.TemporaryDirectory()
        self.addCleanup(temporary.cleanup)
        self.root = Path(temporary.name)
        self.addCleanup(patch.stopall)
        patch.object(cache, 'revision', return_value='producer').start()
        patch.dict(os.environ, {'GITHUB_RUN_ID': '77', 'GITHUB_RUN_ATTEMPT': '1'}).start()
        self.key = {'key': KEY, 'inputs': {'block': 'wine', 'compiler': 'test'}}
        self.release = self.root / 'release'
        self.release.mkdir()
        self.downloads = []
        patch.object(prebuilt, 'download_asset', side_effect=self.download).start()

    def download(self, repository, tag, name, directory):
        self.downloads.append(name)
        shutil.copyfile(self.release / name, directory / name)
        return directory / name

    def wine_tree(self):
        """A small stand-in for the Wine block mounts, including the sealed prefix package."""
        source = self.root / 'source'
        mounts = {'runtime': source / 'runtime', 'pe': source / 'pe', 'closure': source / 'closure',
                  'prefix-package': source / 'prefix-package'}
        for path in mounts.values():
            path.mkdir(parents=True)
        (mounts['runtime'] / 'wineserver').write_bytes(b'\x7fELF server')
        (mounts['runtime'] / 'wineserver').chmod(0o755)
        (mounts['pe'] / 'kernel32.dll').write_bytes(b'MZ kernel32')
        (mounts['closure'] / 'tree-report.json').write_text('{"status": "passed"}')
        (mounts['prefix-package'] / 'prefix.tar.gz').write_bytes(b'sealed prefix archive')
        (mounts['prefix-package'] / 'manifest.json').write_text('{"status": "packaged-for-preflight"}')
        return mounts

    def publish_locally(self, mounts, part_bytes=10):
        """Seal, split and pin like `prebuilt.py publish`, without GitHub."""
        bundle = self.root / 'sealed'
        manifest = cache.seal(bundle, self.key, mounts, list(mounts.values()))
        stem = 'wine-' + KEY[:16]
        shutil.copyfile(bundle / 'manifest.json', self.release / (stem + '.manifest.json'))
        with patch.object(prebuilt, 'PART_BYTES', part_bytes):
            parts = prebuilt.split_payload(bundle / 'payload.tar.gz', self.release, stem)
        entry = {'key': KEY, 'repository': 'owner/repo', 'tag': 'prebuilt-' + stem + '-77',
                 'producer_sha': 'producer', 'run_id': '77',
                 'manifest': {'name': stem + '.manifest.json', 'sha256': cache.sha(bundle / 'manifest.json'),
                              'size': (bundle / 'manifest.json').stat().st_size},
                 'payload': {'sha256': manifest['payload_sha256'], 'size': sum(p['size'] for p in parts),
                             'parts': parts}}
        lock = self.root / 'prebuilt-blocks.lock.json'
        cache.write_json(lock, {'schema_version': 1, 'blocks': {'wine': prebuilt.validate_entry('wine', entry)}})
        return lock, entry

    def test_matching_key_restores_the_block_with_its_prefix_package(self):
        mounts = self.wine_tree()
        lock, entry = self.publish_locally(mounts)
        self.assertGreater(len(entry['payload']['parts']), 1, 'the payload must be split to test joining')
        bundle = self.root / 'cache/wine'
        status = prebuilt.fetch('wine', self.key, bundle, lock)
        self.assertTrue(status['fetched'], status)
        output = {name: self.root / 'restored' / name for name in mounts}
        cache.restore(bundle, self.key, output, list(output.values()))
        for name in ('prefix.tar.gz', 'manifest.json'):
            self.assertEqual((output['prefix-package'] / name).read_bytes(),
                             (mounts['prefix-package'] / name).read_bytes())
        self.assertEqual((output['runtime'] / 'wineserver').stat().st_mode & 0o777, 0o755)

    def test_key_mismatch_never_downloads_a_stale_asset(self):
        lock, _ = self.publish_locally(self.wine_tree())
        changed = {'key': 'b' * 64, 'inputs': {'block': 'wine', 'compiler': 'newer'}}
        status = prebuilt.fetch('wine', changed, self.root / 'cache/wine', lock)
        self.assertFalse(status['fetched'])
        self.assertEqual(status['reason'], 'key mismatch')
        self.assertEqual(self.downloads, [])
        self.assertFalse((self.root / 'cache/wine').exists())

    def test_missing_entry_or_lock_builds_instead(self):
        status = prebuilt.fetch('graphics', self.key, self.root / 'cache/graphics', self.root / 'absent.json')
        self.assertEqual((status['fetched'], status['reason']), (False, 'no lock entry'))

    def test_altered_part_is_rejected_without_leaving_a_bundle(self):
        lock, entry = self.publish_locally(self.wine_tree())
        part = self.release / entry['payload']['parts'][1]['name']
        data = bytearray(part.read_bytes())
        data[0] ^= 0xff
        part.write_bytes(bytes(data))
        status = prebuilt.fetch('wine', self.key, self.root / 'cache/wine', lock)
        self.assertFalse(status['fetched'])
        self.assertIn('hash or size differs', status['reason'])
        self.assertFalse((self.root / 'cache/wine').exists())
        self.assertEqual(list((self.root / 'cache').iterdir()), [])

    def test_locked_manifest_with_other_inputs_is_rejected(self):
        # The lock pins the bytes, but the sealed manifest must also carry this run's exact inputs.
        lock, _ = self.publish_locally(self.wine_tree())
        other = {'key': KEY, 'inputs': {'block': 'wine', 'compiler': 'other'}}
        status = prebuilt.fetch('wine', other, self.root / 'cache/wine', lock)
        self.assertFalse(status['fetched'])
        self.assertIn('inputs differ', status['reason'])
        self.assertFalse((self.root / 'cache/wine').exists())

    def test_lock_rejects_malformed_entries_and_merge_validates(self):
        lock, entry = self.publish_locally(self.wine_tree())
        for field, value in (('key', 'short'), ('tag', 'prebuilt-wine-other-77'), ('repository', 'no slash')):
            with self.subTest(field=field), self.assertRaises(ValueError):
                prebuilt.validate_entry('wine', dict(entry, **{field: value}))
        broken = json.loads(json.dumps(entry))
        broken['payload']['parts'].reverse()
        with self.assertRaises(ValueError):
            prebuilt.validate_entry('wine', broken)
        status = prebuilt.fetch('wine', self.key, self.root / 'cache/wine',
                                self._write(self.root / 'bad.json', {'schema_version': 1, 'blocks': {'wine': broken}}))
        self.assertIn('invalid lock', status['reason'])
        fragment = self._write(self.root / 'fragment.json', {'wine': entry})
        target = self._write(self.root / 'merged.json', {'schema_version': 1, 'blocks': {}})
        self.assertEqual(prebuilt.merge([fragment], target)['blocks']['wine'], entry)
        self._write(fragment, {'wine': broken})
        with self.assertRaises(ValueError):
            prebuilt.merge([fragment], target)

    def _write(self, path, data):
        cache.write_json(path, data)
        return path

    def test_product_cache_uses_prebuilt_only_on_actions_cache_miss_in_reuse_mode(self):
        mounts = self.wine_tree()
        lock, _ = self.publish_locally(mounts)
        output = {name: self.root / 'workspace' / name for name in mounts}
        with patch.object(cache, 'make_keys', return_value={'wine': self.key}), \
                patch.object(cache, 'STATUS', self.root / 'status.json'), \
                patch.object(cache, 'BASE', self.root / 'product-cache'), \
                patch.object(cache, 'mounts', return_value=output), \
                patch.object(cache, 'allowed_links', return_value=list(output.values())), \
                patch.object(cache, 'validate_outputs') as validate, \
                patch.object(cache, 'phase', return_value=contextlib.nullcontext()), \
                patch.object(prebuilt, 'LOCK', lock):
            self.assertFalse(cache.ProductCache('cold').use('wine'))
            self.assertEqual(self.downloads, [])
            controller = cache.ProductCache('reuse')
            self.assertTrue(controller.use('wine'))
        validate.assert_called_once_with('wine')
        self.assertEqual(controller.status['blocks']['wine']['source'], 'prebuilt-release')
        self.assertEqual((output['prefix-package'] / 'prefix.tar.gz').read_bytes(), b'sealed prefix archive')


@unittest.skipUnless(os.name == 'posix', 'Wine block validation reads POSIX permissions')
class WineBlockValidationTests(unittest.TestCase):
    def test_prefix_with_another_fixture_is_rejected(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            build = root / '.deps/wine/runtime/build'
            for name in ('loader/wine', 'loader/wine-preloader', 'server/wineserver'):
                (build / name).parent.mkdir(parents=True, exist_ok=True)
                (build / name).write_bytes(b'\x7fELF')
                (build / name).chmod(0o755)
            (build / 'loader/wine.inf').write_text('inf')
            for name in ('out/wine/wine-runtime-manifest.json', 'out/wine-build.json',
                         'reports/increment15/host-build/unix-report.json'):
                (root / name).parent.mkdir(parents=True, exist_ok=True)
                (root / name).write_text('{}')
            cache.write_json(root / 'sources.lock.json', {'sources': {'wine': {'commit': 'c' * 40}}})
            report = {'status': 'passed', 'unknown_imports': [], 'wine_commit': 'c' * 40}
            cache.write_json(root / 'reports/increment15/host-build/report.json', report)
            tree = {'status': 'passed', 'unexpected_failures': [], 'wine_commit': 'c' * 40}
            cache.write_json(root / 'reports/increment15/host-build/tree-report.json', tree)
            (root / 'out/console32-bare.exe').write_bytes(b'MZ fixture of this build')
            import wine_prefix
            with patch.object(cache, 'ROOT', root), \
                    patch.object(wine_prefix, 'validate_package', return_value={'exe_sha256': cache.sha(
                        root / 'out/console32-bare.exe')}):
                cache.validate_outputs('wine')
            with patch.object(cache, 'ROOT', root), \
                    patch.object(wine_prefix, 'validate_package', return_value={'exe_sha256': '0' * 64}):
                with self.assertRaisesRegex(ValueError, 'different console fixture'):
                    cache.validate_outputs('wine')
            cache.write_json(root / 'reports/increment15/host-build/tree-report.json',
                             dict(tree, status='failed', unexpected_failures=['dlls/user32/user32.dll']))
            with patch.object(cache, 'ROOT', root):
                with self.assertRaisesRegex(ValueError, 'complete pinned host tree'):
                    cache.validate_outputs('wine')


def lock_text(*tags):
    """A valid lock naming `tags` (at most one per block)."""
    blocks = {}
    for tag in tags:
        _, block, short, run = tag.split('-')
        stem = f'{block}-{short}'
        part = {'name': stem + '.payload.tar.gz.part000', 'sha256': '1' * 64, 'size': 5}
        blocks[block] = {'key': short + '0' * 48, 'repository': 'owner/repo', 'tag': tag, 'run_id': run,
                         'manifest': {'name': stem + '.manifest.json', 'sha256': '2' * 64, 'size': 3},
                         'payload': {'sha256': '1' * 64, 'size': 5, 'parts': [part]}}
    return json.dumps({'schema_version': 1, 'blocks': blocks})


class CleanupTests(unittest.TestCase):
    """`cleanup` against a GitHub simulated at the gh command line; a delete is only recorded."""
    NOW = datetime(2026, 12, 24, tzinfo=timezone.utc)
    MAIN, DEV, PULL, BRANCH, UNUSED = (f'prebuilt-wine-{n * 16}-{n}' for n in '12345')

    def setUp(self):
        self.addCleanup(patch.stopall)
        self.releases = []
        for tag in (self.MAIN, self.DEV, self.PULL, self.BRANCH, self.UNUSED):
            self.release(tag)
        self.locks = {'main': lock_text(self.MAIN), 'dev': lock_text(self.DEV),
                      'pull': lock_text(self.PULL), 'branch': lock_text(self.BRANCH)}
        self.pulls = [{'number': 9, 'head': {'sha': 'pull'}}]
        self.branches = [{'ref': 'refs/heads/prebuilt-lock/4-1', 'object': {'sha': 'branch'}}]
        self.truncated = False
        self.broken = ''     # an endpoint that fails
        self.deleted = []
        patch.object(prebuilt.subprocess, 'check_output', side_effect=self.read).start()
        patch.object(prebuilt.subprocess, 'run', side_effect=self.delete).start()

    def release(self, tag, days=30, draft=False):
        published = None if draft else (self.NOW - timedelta(days=days)).strftime('%Y-%m-%dT%H:%M:%SZ')
        # created_at is the commit's date, as on GitHub: it must not count as the age.
        self.releases.append({'id': len(self.releases) + 1, 'tag_name': tag, 'draft': draft,
                              'created_at': '2020-01-01T00:00:00Z', 'published_at': published})

    def read(self, command, **_):
        endpoint = command[-1]
        path = endpoint.removeprefix('repos/owner/repo/').split('?')[0]
        if self.broken and path.startswith(self.broken):
            raise subprocess.CalledProcessError(1, command)
        listings = {'releases': self.releases, 'pulls': self.pulls,
                    'git/matching-refs/heads/prebuilt-lock/': self.branches}
        if path in listings:
            self.assertIn('--paginate', command)
            items = listings[path]
            return json.dumps([items[:2], items[2:]])   # gh --slurp: one list per page
        kind, name = path.rsplit('/', 1)
        if kind == 'git/ref/heads':
            return json.dumps({'object': {'sha': name}})
        if kind == 'git/trees':
            entries = [{'path': 'README.md', 'sha': 'x'}]
            if self.locks[name] is not None:
                entries.append({'path': 'prebuilt-blocks.lock.json', 'sha': name})
            return json.dumps({'truncated': self.truncated, 'tree': entries})
        self.assertEqual(kind, 'git/blobs')
        return json.dumps({'encoding': 'base64', 'content': base64.b64encode(self.locks[name].encode()).decode()})

    def delete(self, command, **options):
        self.assertEqual(command[:4], ['gh', 'api', '--method', 'DELETE'])
        self.assertTrue(options['check'])
        self.deleted.append(command[4].removeprefix('repos/owner/repo/'))

    def cleanup(self, delete=True):
        with contextlib.redirect_stdout(io.StringIO()) as self.printed:
            return prebuilt.cleanup('owner/repo', delete, self.NOW)

    def assert_refused(self, error):
        with self.assertRaises(error):
            self.cleanup()
        self.assertEqual(self.deleted, [])

    def test_only_the_unused_release_and_its_tag_are_deleted(self):
        self.assertEqual(self.cleanup(), [self.UNUSED])
        self.assertEqual(self.deleted, ['releases/5', 'git/refs/tags/' + self.UNUSED])

    def test_each_lock_place_keeps_its_tag(self):
        for place, tag in (('main', self.MAIN), ('dev', self.DEV), ('pull', self.PULL), ('branch', self.BRANCH)):
            with self.subTest(place=place), patch.dict(self.locks, {place: lock_text()}):
                self.assertEqual(self.cleanup(delete=False), [tag, self.UNUSED])

    def test_recent_releases_and_drafts_are_kept(self):
        self.release('prebuilt-graphics-' + 'a' * 16 + '-6', days=6.9)
        self.release('prebuilt-graphics-' + 'b' * 16 + '-7', draft=True)
        self.release('prebuilt-graphics-' + 'c' * 16 + '-8', days=7)
        self.assertEqual(self.cleanup(), ['prebuilt-graphics-' + 'c' * 16 + '-8', self.UNUSED])

    def test_other_tags_are_never_touched(self):
        for tag in ('orbisdesk-04.02-0123456789ab', 'orbisdesk-dev-04.02-0123456789ab', 'prebuilt-other-' + 'a' * 16 + '-1',
                    'prebuilt-wine-' + 'A' * 16 + '-1', 'prebuilt-wine-' + 'a' * 15 + '-1', 'prebuilt-wine-' + 'a' * 16,
                    'prebuilt-wine-' + 'a' * 16 + '-1-rc', 'x-prebuilt-wine-' + 'a' * 16 + '-1',
                    'prebuilt-wine-' + 'a' * 16 + '-1\n'):
            self.release(tag)
        self.assertEqual(self.cleanup(), [self.UNUSED])
        self.assertNotIn('orbisdesk', self.printed.getvalue())

    def test_dry_run_is_the_default_and_deletes_nothing(self):
        for arguments, expected in (([], 0), (['--delete'], 2)):
            with self.subTest(arguments=arguments), contextlib.redirect_stdout(io.StringIO()) as printed:
                prebuilt.main(['cleanup', '--repository', 'owner/repo', *arguments])
                self.assertEqual(len(self.deleted), expected)
                self.assertIn('unused ' + self.UNUSED, printed.getvalue())

    def test_any_failed_read_deletes_nothing(self):
        for endpoint in ('releases', 'pulls', 'git/matching-refs', 'git/ref/heads/main', 'git/ref/heads/dev',
                         'git/trees/pull', 'git/trees/branch', 'git/blobs/main', 'git/blobs/pull'):
            with self.subTest(endpoint=endpoint):
                self.broken = endpoint
                self.assert_refused(subprocess.CalledProcessError)

    def test_unreadable_locks_delete_nothing(self):
        wrong_tag = lock_text(self.PULL).replace(self.PULL, 'prebuilt-wine-other-3')
        for place in self.locks:
            for text in ('{', '[]', '{}', '{"schema_version": 2, "blocks": {}}', wrong_tag):
                with self.subTest(place=place, text=text[:40]), patch.dict(self.locks, {place: text}):
                    self.assert_refused(ValueError)
        self.truncated = True
        self.assert_refused(ValueError)

    def test_a_missing_lock_is_accepted_only_in_a_pull_request(self):
        for place in ('main', 'dev', 'branch'):
            with self.subTest(place=place), patch.dict(self.locks, {place: None}):
                self.assert_refused(ValueError)
        self.locks['pull'] = None   # a PR branch older than the lock names no block
        self.assertEqual(self.cleanup(delete=False), [self.PULL, self.UNUSED])

    def test_a_listing_that_is_not_pages_of_items_is_rejected(self):
        for text in ('[]', '{"message": "error"}', '[{"message": "error"}]'):
            with self.subTest(text=text), patch.object(prebuilt.subprocess, 'check_output', return_value=text):
                self.assert_refused(ValueError)

    def test_a_failed_deletion_stops_and_fails(self):
        self.locks['dev'] = lock_text()
        with patch.object(prebuilt, 'api_delete', side_effect=subprocess.CalledProcessError(1, 'gh')) as delete:
            with self.assertRaises(subprocess.CalledProcessError):
                self.cleanup()
        delete.assert_called_once()

    def test_the_workflow_job_deletes_with_only_the_permissions_it_needs(self):
        job = (prebuilt.ROOT / '.github/workflows/prebuilt-blocks.yml').read_text().split('\n  cleanup:\n')[1]
        self.assertIn('    needs: [block, lock]\n', job)
        self.assertIn('    permissions:\n      contents: write\n      pull-requests: read\n    steps:\n', job)
        self.assertIn('run: python3 tools/ci/prebuilt.py cleanup --delete\n', job)


class TreeFailureTests(unittest.TestCase):
    def test_only_the_wineusb_unix_side_may_fail(self):
        import importlib.util
        spec = importlib.util.spec_from_file_location(
            'tree', Path(__file__).resolve().parents[1] / 'build-host-wine-tree.py')
        tree = importlib.util.module_from_spec(spec)
        spec.loader.exec_module(tree)
        allowed = 'make: *** [Makefile:401234: dlls/wineusb.sys/unixlib.o] Error 1\n'
        self.assertTrue(tree.classify(allowed, 2)['passed'])
        self.assertTrue(tree.classify('', 0)['passed'])
        self.assertFalse(tree.classify('', 2)['passed'], 'a failed make needs a known failed target')
        pe = 'make: *** [Makefile:9: dlls/wineusb.sys/x86_64-windows/wineusb.sys] Error 1\n'
        self.assertEqual(tree.classify(allowed + pe, 2)['unexpected_failures'],
                         ['dlls/wineusb.sys/x86_64-windows/wineusb.sys'])
        other = 'make: *** [Makefile:12: dlls/atl/x86_64-windows/atl.dll] Error 1\n'
        self.assertFalse(tree.classify(other, 2)['passed'])


if __name__ == '__main__':
    unittest.main()
