import json
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / 'scripts'))
import check_diff


class ImportWhitespaceTests(unittest.TestCase):
    def setUp(self):
        self.temp = tempfile.TemporaryDirectory()
        self.addCleanup(self.temp.cleanup)
        self.root = Path(self.temp.name)
        self.git('init', '-q')
        self.git('config', 'user.name', 'Test')
        self.git('config', 'user.email', 'test@example.invalid')
        (self.root / 'original').write_text('preserved upstream bytes  \n')
        self.git('add', '.')
        self.git('commit', '-qm', 'component')
        self.original = self.git('rev-parse', 'HEAD')
        self.tree = self.git('rev-parse', 'HEAD^{tree}')
        self.git('read-tree', '--empty')
        (self.root / 'original').unlink()
        self.git('update-index', '--add', '--cacheinfo', '160000,' + self.original + ',sources/misteross')
        self.git('commit', '-qm', 'parent gitlink')
        self.base = self.git('rev-parse', 'HEAD')
        self.git('update-index', '--force-remove', 'sources/misteross')
        self.git('read-tree', '--prefix=sources/misteross/', '-u', self.original)
        (self.root / 'config').mkdir()
        self.manifest = self.root / 'config/source-imports.toml'
        self.manifest.write_text('[imports.misteross]\n' + '\n'.join(
            key + ' = ' + json.dumps(value) for key, value in {
                'path': 'sources/misteross', 'imported_commit': self.original,
                'prior_gitlink': self.original, 'tree': self.tree}.items()) + '\n')
        self.commit('import')

    def git(self, *args):
        return subprocess.check_output(['git', '-C', str(self.root), *args], stderr=subprocess.DEVNULL).decode().strip()

    def commit(self, message):
        self.git('add', '.')
        self.git('commit', '-qm', message)

    def test_preserved_import_bytes_and_new_branch_pass(self):
        check_diff.check(self.root, self.base)
        check_diff.check(self.root, '0' * 40)

    def test_new_branch_preserves_parent_whitespace_but_checks_new_changes(self):
        (self.root / 'historical.patch').write_text('existing patch bytes  \n')
        self.commit('existing parent patch')
        baseline = self.git('rev-parse', 'HEAD')
        (self.root / 'clean').write_text('new clean content\n')
        self.commit('new branch')
        check_diff.check(self.root, '0' * 40, fallback_base=baseline)
        (self.root / 'new').write_text('new error  \n')
        self.commit('bad new branch content')
        with self.assertRaisesRegex(ValueError, 'trailing whitespace'):
            check_diff.check(self.root, '0' * 40, fallback_base=baseline)

    def test_scoped_kernel_patch_whitespace_exemption(self):
        scope = self.root / 'image/kernel/de25-fpga'
        scope.mkdir(parents=True)
        (scope / '.gitattributes').write_text('bounded-claim.patch -whitespace\n')
        patch = scope / 'bounded-claim.patch'
        patch.write_text(' @@ -1 +1 @@\n \tint kernel_value;\n \n')
        self.commit('preserve upstream patch context')
        check_diff.check(self.root, self.base)

        sibling = patch.with_name('other.patch')
        sibling.write_text(' @@ -1 +1 @@\n \tint unrelated_value;\n')
        self.commit('keep sibling patches checked')
        with self.assertRaisesRegex(ValueError, 'space before tab'):
            check_diff.check(self.root, self.base)

    def test_new_branch_missing_fallback_fails_closed(self):
        with self.assertRaises(subprocess.CalledProcessError):
            check_diff.check(self.root, '0' * 40, fallback_base='refs/remotes/origin/missing')

    def test_new_module_whitespace_fails(self):
        (self.root / 'sources/misteross/added').write_text('new error  \n')
        self.commit('edit module')
        with self.assertRaisesRegex(ValueError, 'trailing whitespace'):
            check_diff.check(self.root, self.base)

    def test_root_whitespace_fails(self):
        (self.root / 'new').write_text('new error  \n')
        self.commit('edit parent')
        with self.assertRaisesRegex(ValueError, 'trailing whitespace'):
            check_diff.check(self.root, self.base)

    def test_tampered_import_tree_fails(self):
        self.manifest.write_text(self.manifest.read_text().replace(self.tree, '0' * 40))
        self.commit('tamper')
        with self.assertRaisesRegex(ValueError, 'import tree'):
            check_diff.check(self.root, self.base)

    def test_validation_payload_guard_allows_small_docs_and_deletions_and_rejects_bulk(self):
        baseline = self.git('rev-parse', 'HEAD')
        summary = self.root / 'docs/validation/2026-12-01-sample/summary.md'
        summary.parent.mkdir(parents=True)
        summary.write_text('# Summary\n')
        receipt = summary.with_name('receipt.json')
        receipt.write_text('{"ok": true}\n')
        old_png = summary.with_name('legacy.png')
        old_png.write_bytes(b'oldpng')
        self.commit('seed baseline validation')
        base = self.git('rev-parse', 'HEAD')

        # Deletion of bulk payload is allowed; small md/json additions are allowed.
        old_png.unlink()
        (summary.with_name('notes.md')).write_text('All checks ok.\n')
        self.commit('delete legacy png and add small note')
        check_diff.check(self.root, base)

        # New forbidden bulk suffix fails.
        bad_base = self.git('rev-parse', 'HEAD')
        new_png = self.root / 'sources/misteross/docs/validation/2026-12-01-sample/frame.png'
        new_png.parent.mkdir(parents=True)
        new_png.write_bytes(b'pngdata')
        self.commit('add forbidden png')
        with self.assertRaisesRegex(ValueError, r'bulk validation payload \(\.png\).*archive_validation\.py'):
            check_diff.check(self.root, bad_base)

        # Reset branch tip to clean state and test oversize JSON fails while ~150 KiB Markdown passes.
        self.git('reset', '--hard', bad_base)
        medium_md = summary.with_name('census-table.md')
        medium_md.write_text('# Census\n' + ('| col | val |\n' * 11000))
        self.commit('add 150 KiB markdown summary table')
        check_diff.check(self.root, bad_base)

        big_md_base = self.git('rev-parse', 'HEAD')
        oversized_md = summary.with_name('huge.md')
        oversized_md.write_text('# Huge\n' + ('x' * (260 * 1024)) + '\n')
        self.commit('add oversized 260 KiB markdown')
        with self.assertRaisesRegex(ValueError, r'exceeds 262144 byte limit.*archive_validation\.py'):
            check_diff.check(self.root, big_md_base)

        self.git('reset', '--hard', big_md_base)
        big_json = summary.with_name('large.json')
        big_json.write_text('{' + '"x": 1, ' * 15000 + '"end": 0}\n')
        self.commit('add oversized json')
        with self.assertRaisesRegex(ValueError, r'exceeds 102400 byte limit.*archive_validation\.py'):
            check_diff.check(self.root, big_md_base)

        # Reset branch tip and verify renaming an existing binary into docs/validation fails.
        self.git('reset', '--hard', bad_base)
        outside_png = self.root / 'fixtures/captured.png'
        outside_png.parent.mkdir(parents=True, exist_ok=True)
        outside_png.write_bytes(b'pngbytes-not-trivial-size' * 10)
        self.commit('seed png outside validation')
        rename_base = self.git('rev-parse', 'HEAD')
        self.git('mv', 'fixtures/captured.png', 'docs/validation/2026-12-01-sample/captured.png')
        self.commit('move png into validation')
        with self.assertRaisesRegex(ValueError, r'bulk validation payload \(\.png\).*archive_validation\.py'):
            check_diff.check(self.root, rename_base)
        _ = baseline
