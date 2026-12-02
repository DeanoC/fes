"""Unit tests for scripts/sim_jobs.py."""
from __future__ import annotations

from pathlib import Path
import subprocess
import tempfile
import unittest
from unittest import mock

from scripts import sim_jobs


class SimJobsTests(unittest.TestCase):
    def test_expand_targets_from_cores_and_explicit(self):
        smoke = sim_jobs.expand_targets(["pcxt"], [], tier="smoke")
        self.assertIn("sim-fes-pcxt-smoke", smoke)
        self.assertNotIn("sim-fes-pcxt-dos", smoke)

        full = sim_jobs.expand_targets(["pcxt"], ["sim-fes-de25-x87", "sim-fes-pcxt-dos"], tier="full")
        self.assertIn("sim-fes-pcxt-dos", full)
        self.assertIn("sim-fes-de25-x87", full)
        self.assertEqual(full.count("sim-fes-pcxt-dos"), 1)

        with self.assertRaises(SystemExit):
            sim_jobs.expand_targets([], ["bad;target"])

    def test_pick_prefers_clean_local_and_spills_to_burst_when_local_busy(self):
        gib = 1024 ** 2
        clean_boat = {"host": "powerboat", "available_kib": 30 * gib, "load_1m": 1.2,
                      "cpus": 24, "held_quartus_slots": 0, "home": "/home/u"}
        busy_boat = dict(clean_boat, held_quartus_slots=1)
        busy_chip = {"host": "chip-30x0-ai-dev", "available_kib": 10 * gib, "load_1m": 12.0,
                     "cpus": 16, "held_quartus_slots": 1, "home": "/home/u"}
        clean_burst = {"host": "fes-gcp-burst", "available_kib": 54 * gib, "load_1m": 0.1,
                       "cpus": 16, "held_quartus_slots": 0, "home": "/home/u"}

        probed = []
        def fake_probe(host, timeout=30):
            probed.append(host)
            return {"powerboat": clean_boat, "chip-30x0-ai-dev": busy_chip, "fes-gcp-burst": clean_burst}[host]

        with mock.patch.object(sim_jobs, "probe", side_effect=fake_probe), \
                mock.patch.object(sim_jobs, "active_burst_hosts", return_value=("fes-gcp-burst",)):
            host, _, clean = sim_jobs.pick()
        self.assertEqual(host, "powerboat")
        self.assertTrue(clean)
        self.assertNotIn("fes-gcp-burst", probed, "burst host must not be probed when a local host is clean")

        probed.clear()
        def busy_local_probe(host, timeout=30):
            probed.append(host)
            return {"powerboat": busy_boat, "chip-30x0-ai-dev": busy_chip, "fes-gcp-burst": clean_burst}[host]

        with mock.patch.object(sim_jobs, "probe", side_effect=busy_local_probe), \
                mock.patch.object(sim_jobs, "active_burst_hosts", return_value=("fes-gcp-burst",)):
            host, _, clean = sim_jobs.pick()
        self.assertEqual(host, "fes-gcp-burst")
        self.assertTrue(clean)
        self.assertIn("fes-gcp-burst", probed)

    def test_remote_wakes_burst_host_when_local_hosts_busy_and_burst_offline(self):
        gib = 1024 ** 2
        busy_boat = {"host": "powerboat", "available_kib": 20 * gib, "load_1m": 18.0,
                     "cpus": 24, "held_quartus_slots": 2, "home": "/home/u"}
        busy_chip = {"host": "chip-30x0-ai-dev", "available_kib": 10 * gib, "load_1m": 12.0,
                     "cpus": 16, "held_quartus_slots": 1, "home": "/home/u"}
        burst_awake = {"host": "fes-gcp-burst", "available_kib": 56 * gib, "load_1m": 0.2,
                       "cpus": 16, "held_quartus_slots": 0, "home": "/home/u"}
        awake = {"flag": False}

        def fake_probe(host, timeout=30):
            if host == "powerboat":
                return busy_boat
            if host == "chip-30x0-ai-dev":
                return busy_chip
            return burst_awake if awake["flag"] else {"host": host, "error": "offline"}

        def fake_wake(host, deadline):
            awake["flag"] = True
            return True

        with mock.patch.object(sim_jobs, "probe", side_effect=fake_probe), \
                mock.patch.object(sim_jobs, "active_burst_hosts", return_value=("fes-gcp-burst",)), \
                mock.patch.object(sim_jobs, "_wake_burst_host", side_effect=fake_wake) as wake_mock, \
                mock.patch.object(sim_jobs, "resolve_pushed", return_value="a" * 40), \
                mock.patch.object(sim_jobs, "local_host", return_value="powerboat"), \
                mock.patch.object(sim_jobs.subprocess, "check_output", return_value="https://github.com/DeanoC/fes\n"), \
                mock.patch.object(sim_jobs.subprocess, "run", return_value=subprocess.CompletedProcess([], 0)) as ran:
            rc = sim_jobs.remote("auto", "HEAD", ["pcxt"], [], tier="smoke")

        self.assertEqual(rc, 0)
        wake_mock.assert_called_once()
        self.assertIn("fes-gcp-burst", ran.call_args.args[0])

    def test_remote_script_is_valid_bash_with_disk_guard_and_isolated_worktrees(self):
        script, run_dir = sim_jobs.remote_script(
            commit="b" * 40,
            host="fes-gcp-burst",
            home="/home/u",
            targets=["sim-fes-pcxt-dos", "sim-fes-pc386"],
            origin="https://github.com/DeanoC/fes",
            stamp="20261202T120000Z",
            jobs=4,
            cap_minutes=60,
        )
        self.assertRegex(run_dir, r"^/data/projects/fes-sim/runs/bbbbbbbbbbbb-20261202T120000Z-[0-9a-f]{6}$")
        self.assertIn("df --output=avail", script)
        self.assertIn("ci_verilator.sh", script)
        self.assertIn("xargs -P 4", script)
        self.assertIn("worktree add -q --detach", script)
        with tempfile.TemporaryDirectory() as tmp:
            script_path = Path(tmp) / "remote.sh"
            script_path.write_text(script, encoding="utf-8")
            check = subprocess.run(["bash", "-n", str(script_path)], text=True, capture_output=True)
        self.assertEqual(check.returncode, 0, check.stderr)


if __name__ == "__main__":
    unittest.main()
