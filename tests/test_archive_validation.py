from io import BytesIO
from pathlib import Path
import subprocess
import tarfile
import tempfile
import unittest
from unittest.mock import patch

from scripts import archive_validation


class ArchiveValidationTests(unittest.TestCase):
    def test_collect_manifest_preserves_existing_sha256sums_and_formats_pointer(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp) / 'record'
            (root / 'frames').mkdir(parents=True)
            (root / 'summary.md').write_text('# Pass\n')
            (root / 'frames' / 'boot.png').write_bytes(b'pngbytes')
            (root / 'SHA256SUMS').write_text('original-record-checksum  summary.md\n')

            entries = archive_validation.collect_manifest(root)
            self.assertEqual([rel for rel, _, _ in entries], ['SHA256SUMS', 'frames/boot.png', 'summary.md'])
            sums = archive_validation.format_sha256sums(entries)
            self.assertIn('  SHA256SUMS\n', sums)
            self.assertIn('  frames/boot.png\n', sums)
            self.assertIn('  summary.md\n', sums)

            md = archive_validation.format_pointer_markdown(
                '2026-12-01-sample', 'wizball', '/beast/archive/fes-validation', entries, 'abc123',
            )
            self.assertIn('wizball:/beast/archive/fes-validation/2026-12-01-sample', md)
            self.assertIn('Files archived:** 3', md)
            self.assertIn('abc123', md)

    def test_stream_archive_preserves_existing_sha256sums_even_on_ssh_failure(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp) / 'record'
            root.mkdir()
            original = 'existing-digest  data.txt\n'
            (root / 'SHA256SUMS').write_text(original)
            (root / 'data.txt').write_text('payload\n')
            streamed = bytearray()

            def fake_run(cmd, *, stdin=None, check=False, **kwargs):
                if stdin is not None:
                    streamed.extend(stdin.read())
                    raise subprocess.CalledProcessError(255, cmd)
                return subprocess.CompletedProcess(cmd, 0)

            with patch.object(archive_validation.subprocess, 'run', side_effect=fake_run):
                with self.assertRaises(subprocess.CalledProcessError):
                    archive_validation.archive_record(root, '2026-12-01-preserve')

            self.assertEqual((root / 'SHA256SUMS').read_text(), original)
            with tarfile.open(fileobj=BytesIO(bytes(streamed)), mode='r:*') as tf:
                names = set(tf.getnames())
            self.assertEqual(names, {'SHA256SUMS', 'data.txt', archive_validation.MANIFEST_NAME})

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
