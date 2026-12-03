"""Local filesystem tests for preserving product candidates on the private NFS."""
import json
import sys
import tempfile
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import nfs_candidate


class CandidateTests(unittest.TestCase):
    def setUp(self):
        self.temporary = tempfile.TemporaryDirectory()
        self.addCleanup(self.temporary.cleanup)
        self.root = Path(self.temporary.name)
        self.source = self.root / 'release'
        self.source.mkdir()
        (self.source / 'OrbisDesk.pkg').write_bytes(b'package bytes')
        (self.source / 'BUILD-MANIFEST.txt').write_text('build identity\n')
        self.cache = self.root / 'cache'
        self.cache.mkdir()

    def publish(self):
        return nfs_candidate.publish(self.source, self.cache, '12345', '2', 'a' * 40)

    def test_copy_is_hash_manifested_and_staged_atomically(self):
        destination, manifest = self.publish()
        self.assertEqual((destination / 'OrbisDesk.pkg').read_bytes(), b'package bytes')
        self.assertEqual(manifest['source_sha'], 'a' * 40)
        record = next(item for item in manifest['files'] if item['path'] == 'OrbisDesk.pkg')
        self.assertEqual(record['bytes'], len(b'package bytes'))
        self.assertEqual(record['sha256'], nfs_candidate.digest(destination / 'OrbisDesk.pkg'))
        saved = json.loads((destination / 'candidate.json').read_text())
        self.assertEqual(saved, manifest)
        self.assertFalse(any(path.name.startswith('.12345-2.incoming-') for path in destination.parent.iterdir()))

    def test_existing_candidate_is_never_overwritten(self):
        destination, _ = self.publish()
        with self.assertRaises(FileExistsError):
            self.publish()
        self.assertEqual((destination / 'OrbisDesk.pkg').read_bytes(), b'package bytes')

    def test_source_symlink_is_rejected(self):
        (self.source / 'escape').symlink_to(self.root / 'outside')
        with self.assertRaisesRegex(ValueError, 'symlink'):
            self.publish()

    def test_missing_package_is_rejected(self):
        (self.source / 'OrbisDesk.pkg').unlink()
        with self.assertRaisesRegex(ValueError, 'OrbisDesk.pkg'):
            self.publish()

    def test_symlinked_cache_is_rejected(self):
        alias = self.root / 'cache-alias'
        alias.symlink_to(self.cache, target_is_directory=True)
        with self.assertRaisesRegex(ValueError, 'real absolute directory'):
            nfs_candidate.publish(self.source, alias, '12345', '2', 'a' * 40)


if __name__ == '__main__':
    unittest.main()
