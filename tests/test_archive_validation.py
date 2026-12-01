from pathlib import Path
import tempfile
import unittest
from unittest.mock import patch

from scripts import archive_validation


class ArchiveValidationTests(unittest.TestCase):
    def test_collect_manifest_and_format_pointer(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp) / 'record'
            (root / 'frames').mkdir(parents=True)
            (root / 'summary.md').write_text('# Pass\n')
            (root / 'frames' / 'boot.png').write_bytes(b'pngbytes')
            (root / 'SHA256SUMS').write_text('stale')

            entries = archive_validation.collect_manifest(root)
            self.assertEqual([rel for rel, _, _ in entries], ['frames/boot.png', 'summary.md'])
            sums = archive_validation.format_sha256sums(entries)
            self.assertIn('  frames/boot.png\n', sums)
            self.assertIn('  summary.md\n', sums)

            md = archive_validation.format_pointer_markdown(
                '2026-12-01-sample', 'wizball', '/beast/archive/fes-validation', entries, 'abc123',
            )
            self.assertIn('wizball:/beast/archive/fes-validation/2026-12-01-sample', md)
            self.assertIn('Files archived:** 2', md)
            self.assertIn('abc123', md)

    def test_rejects_traversal_and_absolute_names(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp) / 'record'
            root.mkdir()
            (root / 'a.txt').write_text('ok\n')
            for bad in ('', '../escape', '/abs/path', 'a/../b', '.'):
                with self.subTest(name=bad):
                    with self.assertRaises(ValueError):
                        archive_validation.archive_record(root, bad, dry_run=True)

    def test_dry_run_skips_ssh_and_pointer_write(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp) / 'record'
            pointer = Path(tmp) / 'pointer'
            root.mkdir()
            (root / 'evidence.json').write_text('{"ok":true}\n')
            with patch.object(archive_validation.subprocess, 'run') as mock_run:
                result = archive_validation.archive_record(
                    root, '2026-12-01-dry', pointer_dir=pointer, dry_run=True,
                )
            mock_run.assert_not_called()
            self.assertTrue(result['dry_run'])
            self.assertEqual(result['file_count'], 1)
            self.assertFalse((pointer / 'README.md').exists())


if __name__ == '__main__':
    unittest.main()
