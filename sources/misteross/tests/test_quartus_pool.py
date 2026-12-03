"""Host-owned Quartus pools: file precedence, fail closed, shared locks, RSS."""
import contextlib
import io
import os
from pathlib import Path
import subprocess
import sys
import tempfile
import time
import unittest
from unittest import mock

MISTEROSS = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(MISTEROSS))

from scripts import quartus_pool_compat as compat  # noqa: E402
from scripts import quartus_jobs  # noqa: E402
from scripts import quartus_tools as qt  # noqa: E402


def _pool_text(*, pro, lite, peak_pro=26, peak_lite=6, ram=62, reserve=8, hostname=None) -> str:
    host = f'hostname = "{hostname}"\n' if hostname else ""
    return (
        f"{host}"
        f"ram_gib = {ram}\n"
        f"reserve_gib = {reserve}\n"
        f"\n"
        f"[peak_rss_gib]\n"
        f"pro = {peak_pro}\n"
        f"lite = {peak_lite}\n"
        f"\n"
        f"[slots]\n"
        f"pro = {pro}\n"
        f"lite = {lite}\n"
    )


class HostPoolTests(unittest.TestCase):
    def setUp(self):
        self.directory = tempfile.TemporaryDirectory()
        self.addCleanup(self.directory.cleanup)
        self.root = Path(self.directory.name)
        # A pool file already on this machine must not leak into these cases.
        self.env = mock.patch.dict(os.environ, {qt.POOL_FILE_ENV: ""})
        self.env.start()
        self.addCleanup(self.env.stop)

    def write(self, name: str, text: str) -> Path:
        path = self.root / name
        path.write_text(text)
        return path

    def test_candidates_are_env_then_home_then_etc(self):
        with mock.patch.dict(os.environ, {qt.POOL_FILE_ENV: ""}):
            os.environ.pop(qt.POOL_FILE_ENV, None)
            self.assertEqual(qt.pool_file_candidates(), (
                Path.home() / ".config" / "fes" / "quartus-pool.toml",
                Path("/etc/fes/quartus-pool.toml"),
            ))
        with mock.patch.dict(os.environ, {qt.POOL_FILE_ENV: "/var/tmp/quartus-pool.toml"}):
            self.assertEqual(qt.pool_file_candidates(), (Path("/var/tmp/quartus-pool.toml"),))

    def test_the_first_existing_default_file_wins_over_the_in_repo_table(self):
        home = self.write("home.toml", _pool_text(pro='["/slots/home-pro.lock"]', lite="1"))
        etc = self.write("etc.toml", _pool_text(pro='["/slots/etc-pro.lock"]', lite="1"))
        with mock.patch.object(qt, "pool_file_candidates", return_value=(home, etc)), \
                mock.patch.object(qt.socket, "gethostname", return_value="fes-gcp-burst"):
            self.assertEqual(qt.lease_pool("pro"), ("/slots/home-pro.lock",))
            self.assertEqual(qt.lease_pool("lite"), (qt.canonical_slot("lite", 1),))
            self.assertEqual(qt.peak_rss_gib("pro"), 26)
            # The file describes this machine. Another host stays on the in-repo table.
            self.assertEqual(qt.lease_pool("pro", "powerboat")[-1], "/tmp/lander-quartus-powerboat-pro.lock")
        home.unlink()
        with mock.patch.object(qt, "pool_file_candidates", return_value=(home, etc)), \
                mock.patch.object(qt.socket, "gethostname", return_value="fes-gcp-burst"):
            self.assertEqual(qt.lease_pool("pro"), ("/slots/etc-pro.lock",))

    def test_the_env_file_wins_and_a_missing_env_file_does_not_fall_through(self):
        chosen = self.write("env.toml", _pool_text(
            pro='["/slots/env-pro.lock", "/slots/env-pro-2.lock"]', lite="3", hostname="fes-gcp-burst"))
        missing = self.root / "missing.toml"
        with mock.patch.dict(os.environ, {qt.POOL_FILE_ENV: str(chosen)}), \
                mock.patch.object(qt.socket, "gethostname", return_value="fes-gcp-burst"):
            self.assertEqual(qt.lease_pool("pro"), ("/slots/env-pro.lock", "/slots/env-pro-2.lock"))
            self.assertEqual(qt.lease_pool("lite"), (
                qt.canonical_slot("lite", 1), qt.canonical_slot("lite", 2), qt.canonical_slot("lite", 3)))
            # In-repo burst pro is pro-1 and pro-2. The file replaced pro-1's path.
            self.assertNotEqual(qt.lease_pool("pro"), qt.LEASE_POOLS["fes-gcp-burst"]["pro"])
        with mock.patch.dict(os.environ, {qt.POOL_FILE_ENV: str(missing)}):
            with self.assertRaises(qt.QuartusLeaseError) as caught:
                qt.lease_pool("pro", "fes-gcp-burst")
        self.assertIn(str(missing), str(caught.exception))
        self.assertNotIn("fes-quartus-pro-1", str(caught.exception))

    def test_a_replaced_lease_table_ignores_the_host_file(self):
        # The embedding the lease tests already use: private slots, no host file.
        chosen = self.write("env.toml", _pool_text(pro='["/slots/env-pro.lock"]', lite="1"))
        private = {"pro": ("/tmp/private-pro.lock",), "lite": ("/tmp/private-lite.lock",)}
        with mock.patch.dict(os.environ, {qt.POOL_FILE_ENV: str(chosen)}), \
                mock.patch.object(qt, "LEASE_POOLS", {}), \
                mock.patch.object(qt, "DEFAULT_POOL", private), \
                mock.patch.object(qt.socket, "gethostname", return_value="fes-gcp-burst"):
            self.assertEqual(qt.lease_pool("pro"), ("/tmp/private-pro.lock",))

    def test_an_unknown_host_is_refused_until_it_opts_in(self):
        with self.assertRaises(qt.QuartusLeaseError) as caught:
            qt.lease_pool("pro", "not-a-build-host")
        message = str(caught.exception)
        self.assertIn("not-a-build-host", message)
        self.assertIn(qt.ALLOW_UNLISTED_ENV, message)
        self.assertIn(qt.canonical_slot("pro", 1), message)
        with mock.patch.dict(os.environ, {qt.ALLOW_UNLISTED_ENV: "1"}):
            self.assertEqual(qt.lease_pool("pro", "not-a-build-host"), qt.DEFAULT_POOL["pro"])
            self.assertEqual(qt.lease_pool("lite", "not-a-build-host"), (qt.canonical_slot("lite", 1),))

    def test_a_pool_file_for_another_machine_is_refused(self):
        chosen = self.write("wrong.toml", _pool_text(
            pro="2", lite="1", hostname="powerboat"))
        with mock.patch.dict(os.environ, {qt.POOL_FILE_ENV: str(chosen)}), \
                mock.patch.object(qt.socket, "gethostname", return_value="fes-gcp-burst"):
            with self.assertRaises(qt.QuartusLeaseError) as caught:
                qt.lease_pool("pro")
        self.assertIn("powerboat", str(caught.exception))
        self.assertIn("fes-gcp-burst", str(caught.exception))

    def test_a_pool_file_rejects_slot_zero_and_a_peak_that_cannot_fit(self):
        legacy = self.write("legacy.toml", _pool_text(pro='["/tmp/fes-quartus-pro-0.lock"]', lite="1"))
        huge = self.write("huge.toml", _pool_text(pro="2", lite="1", peak_pro=55, ram=62, reserve=8))
        with mock.patch.dict(os.environ, {qt.POOL_FILE_ENV: str(legacy)}):
            with self.assertRaises(qt.QuartusLeaseError) as caught:
                qt.lease_pool("pro", "fes-gcp-burst")
        self.assertIn("slot 0", str(caught.exception))
        with mock.patch.dict(os.environ, {qt.POOL_FILE_ENV: str(huge)}):
            with self.assertRaises(qt.QuartusLeaseError) as caught:
                qt.read_host_pool()
        self.assertIn("does not fit", str(caught.exception))

    def test_default_pool_shares_the_burst_slots(self):
        burst = qt.LEASE_POOLS["fes-gcp-burst"]
        for edition in ("pro", "lite"):
            shared = qt.canonical_slot(edition, 1)
            self.assertEqual(qt.DEFAULT_POOL[edition], (shared,))
            self.assertEqual(burst[edition][0], shared)
            self.assertNotIn(qt.legacy_unlisted_lock(edition), burst[edition])
            self.assertNotIn(qt.legacy_unlisted_lock(edition), qt.DEFAULT_POOL[edition])
        # Powerboat's first Pro slot is the same canonical path. chip's Pro slot
        # is Lander's lock; slot 0 is mapped onto that by the compat script.
        self.assertEqual(qt.LEASE_POOLS["powerboat"]["pro"][0], qt.canonical_slot("pro", 1))
        self.assertNotEqual(qt.LEASE_POOLS["chip-30x0-ai-dev"]["pro"][0], qt.canonical_slot("pro", 1))
        burst_file = self.write("burst.toml", _pool_text(pro="2", lite="3", hostname="fes-gcp-burst"))
        self.assertEqual(qt.parse_host_pool(burst_file).slots, qt.LEASE_POOLS["fes-gcp-burst"])

    def test_admission_reserves_the_measured_de25_pro_peak(self):
        self.assertEqual(qt.PEAK_RSS_GIB["pro"], 9)
        self.assertEqual(qt.peak_rss_gib("pro", "fes-gcp-burst"), 26)
        self.assertEqual(qt.peak_rss_gib("pro", "powerboat"), 26)
        self.assertEqual(qt.peak_rss_gib("pro", "chip-30x0-ai-dev"), 9)
        self.assertEqual(qt.peak_rss_gib("lite", "fes-gcp-burst"), 6)
        with mock.patch.dict(os.environ, {qt.ALLOW_UNLISTED_ENV: "1"}):
            self.assertEqual(qt.resolve_pool("one-off-host").peaks["pro"], 9)
        gib = 1024 ** 2
        burst = {"host": "fes-gcp-burst", "free": 1, "available_kib": 20 * gib, "reserved_kib": 0}
        self.assertIn("26 GiB needed", quartus_jobs.not_ready_reason(burst, "pro"))
        chip_ok = {"host": "chip-30x0-ai-dev", "free": 1, "available_kib": 10 * gib, "reserved_kib": 0}
        self.assertIsNone(quartus_jobs.not_ready_reason(chip_ok, "pro"))
        chip_short = {"host": "chip-30x0-ai-dev", "free": 1, "available_kib": 8 * gib, "reserved_kib": 0}
        self.assertIn("9 GiB needed", quartus_jobs.not_ready_reason(chip_short, "pro"))
        # A host file can raise the reservation above the in-repo figure.
        chosen = self.write("peaks.toml", _pool_text(pro="2", lite="1", peak_pro=27, hostname="fes-gcp-burst"))
        with mock.patch.dict(os.environ, {qt.POOL_FILE_ENV: str(chosen)}), \
                mock.patch.object(qt.socket, "gethostname", return_value="fes-gcp-burst"):
            self.assertEqual(qt.peak_rss_gib("pro"), 27)
            self.assertEqual(qt.lease_pool("pro")[0], qt.canonical_slot("pro", 1))
            self.assertIn("27 GiB needed", quartus_jobs.not_ready_reason(burst, "pro"))
            self.assertEqual(qt.peak_rss_gib("pro", "powerboat"), 26)


class CompatLinkTests(unittest.TestCase):
    def setUp(self):
        self.directory = tempfile.TemporaryDirectory()
        self.addCleanup(self.directory.cleanup)
        self.root = Path(self.directory.name)

    def test_burst_slot_zero_maps_onto_slot_one_and_chip_pro_maps_onto_its_only_slot(self):
        burst = compat.compat_links(qt.LEASE_POOLS["fes-gcp-burst"], self.root)
        self.assertIn((self.root / "fes-quartus-pro-0.lock", qt.canonical_slot("pro", 1)), burst)
        self.assertIn((self.root / "fes-quartus-lite-0.lock", qt.canonical_slot("lite", 1)), burst)
        chip = dict(compat.compat_links(qt.LEASE_POOLS["chip-30x0-ai-dev"], self.root))
        self.assertEqual(chip[self.root / "fes-quartus-pro-0.lock"], "/tmp/lander-quartus-3090.lock")
        self.assertEqual(chip[self.root / "fes-quartus-lite-0.lock"], qt.canonical_slot("lite", 1))

    def test_install_replaces_an_unheld_regular_file_and_is_idempotent(self):
        link = self.root / "fes-quartus-pro-0.lock"
        link.write_text("old checkout created a private inode\n")
        target = qt.canonical_slot("pro", 1)
        self.assertIn("replace file", compat.apply_link(link, target, dry_run=True))
        self.assertFalse(link.is_symlink(), "dry-run must not replace the file")
        message = compat.apply_link(link, target)
        self.assertIn("replace file", message)
        self.assertTrue(link.is_symlink())
        self.assertEqual(os.readlink(link), target)
        self.assertIn("keep", compat.apply_link(link, target))
        snippet = compat.tmpfiles_snippet([(link, target)])
        self.assertIn(f"L {link} - - - - {target}", snippet)
        self.assertNotIn("L+", snippet)

    def test_install_retries_when_an_old_checkout_creates_slot_zero_first(self):
        link = self.root / "fes-quartus-pro-0.lock"
        target = qt.canonical_slot("pro", 1)
        original_symlink = Path.symlink_to
        created = False

        def create_then_link(path, destination, *args, **kwargs):
            nonlocal created
            if path == link and not created:
                path.write_text("old checkout won the create race\n")
                created = True
            return original_symlink(path, destination, *args, **kwargs)

        with mock.patch.object(Path, "symlink_to", create_then_link):
            message = compat.apply_link(link, target)
        self.assertTrue(created)
        self.assertIn("replace file", message)
        self.assertEqual(os.readlink(link), target)

    def test_install_refuses_to_detach_a_file_open_before_the_old_flock(self):
        link = self.root / "fes-quartus-pro-0.lock"
        link.write_text("old checkout lock\n")
        original = link.stat()
        opened = self.root / "opened"
        release = self.root / "release"
        locked = self.root / "locked"
        child_script = self.root / "old-checkout.py"
        child_script.write_text(
            "import fcntl, os, sys, time\n"
            "from pathlib import Path\n"
            "fd = os.open(sys.argv[1], os.O_RDWR | os.O_APPEND)\n"
            "Path(sys.argv[2]).touch()\n"
            "while not Path(sys.argv[3]).exists(): time.sleep(0.01)\n"
            "fcntl.flock(fd, fcntl.LOCK_EX)\n"
            "Path(sys.argv[4]).touch()\n"
            "time.sleep(0.2)\n"
        )
        child = subprocess.Popen([sys.executable, str(child_script), str(link), str(opened),
                                  str(release), str(locked)])
        try:
            deadline = time.monotonic() + 10
            while not opened.exists() and time.monotonic() < deadline:
                time.sleep(0.01)
            self.assertTrue(opened.exists(), "old checkout did not open slot 0")
            with self.assertRaises(qt.QuartusLeaseError) as caught:
                compat.apply_link(link, qt.canonical_slot("pro", 1))
            self.assertIn(str(child.pid), str(caught.exception))
            self.assertFalse(link.is_symlink())
            self.assertEqual((link.stat().st_dev, link.stat().st_ino), (original.st_dev, original.st_ino))

            release.touch()
            deadline = time.monotonic() + 10
            while not locked.exists() and time.monotonic() < deadline:
                time.sleep(0.01)
            self.assertTrue(locked.exists(), "old checkout could not lock the restored slot inode")
            self.assertIn(child.pid, qt.flock_holders(str(link)))
        finally:
            release.touch()
            try:
                child.wait(timeout=5)
            except subprocess.TimeoutExpired:
                child.kill()
                child.wait(timeout=5)

    def test_install_refuses_a_held_regular_file(self):
        link = self.root / "fes-quartus-pro-0.lock"
        link.write_text("")
        holder = subprocess.Popen(["flock", str(link), "sleep", "30"])
        self.addCleanup(holder.wait)
        self.addCleanup(holder.kill)
        deadline = time.monotonic() + 10
        while not qt.flock_holders(str(link)) and time.monotonic() < deadline:
            time.sleep(0.05)
        self.assertTrue(qt.flock_holders(str(link)))
        with self.assertRaises(qt.QuartusLeaseError) as caught:
            compat.apply_link(link, qt.canonical_slot("pro", 1))
        self.assertIn(str(holder.pid), str(caught.exception))
        self.assertFalse(link.is_symlink())

    def test_cli_dry_run_prints_the_burst_links_and_writes_nothing(self):
        pool = qt.QuartusPool(slots=qt.LEASE_POOLS["fes-gcp-burst"], peaks=dict(qt.PEAK_RSS_GIB),
                              hostname="fes-gcp-burst", source="test")
        stdout = io.StringIO()
        with mock.patch.object(qt, "resolve_pool", return_value=pool), contextlib.redirect_stdout(stdout):
            code = compat.main(["install", "--dry-run", "--link-dir", str(self.root),
                                "--write-tmpfiles", str(self.root / "tmpfiles.conf")])
        self.assertEqual(code, 0)
        self.assertIn("would write", stdout.getvalue())
        self.assertFalse((self.root / "fes-quartus-pro-0.lock").exists())
        self.assertFalse((self.root / "tmpfiles.conf").exists())
        with mock.patch.object(qt, "resolve_pool", return_value=pool), contextlib.redirect_stdout(io.StringIO()):
            code = compat.main(["install", "--link-dir", str(self.root)])
        self.assertEqual(code, 0)
        self.assertEqual(os.readlink(self.root / "fes-quartus-pro-0.lock"), qt.canonical_slot("pro", 1))
        self.assertEqual(os.readlink(self.root / "fes-quartus-lite-0.lock"), qt.canonical_slot("lite", 1))


if __name__ == "__main__":
    unittest.main()
