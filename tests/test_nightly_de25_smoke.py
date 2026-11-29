import os
from pathlib import Path
import runpy
import subprocess
import tempfile
import unittest
from unittest.mock import patch


ADAPTER = Path(__file__).resolve().parents[1] / "scripts/powerboat/nightly-de25-smoke.py"


class NightlyDe25SmokeTest(unittest.TestCase):
    def test_records_claim_software_and_runs_checker_on_required_frames(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            out = root / "out"
            frames = out / "fr"
            frames.mkdir(parents=True)
            expected_frames = [frames / name for name in
                               ("05-boot-000.png", "10-core.png", "11-core.png")]
            for frame in expected_frames:
                frame.write_bytes(b"frame")
            checker = root / "checker.py"
            checker.write_text("# fixture\n")
            invocations = []

            menu_adapter = ADAPTER.with_name("nightly-menu-smoke.py")

            def fake_run(argv, **kwargs):
                invocations.append((argv, kwargs))
                if argv[0] == Path(root) / "lander-hilq/kits/kssh":
                    self.assertEqual(argv[1], "D25")
                    self.assertIn("active-$name", argv[2])
                    return subprocess.CompletedProcess(argv, 0, b"running-software\n", b"")
                if Path(argv[1]) == menu_adapter:
                    self.assertEqual(kwargs["env"]["C_API"], "http://127.0.0.1:19789")
                    self.assertEqual(kwargs["env"]["C_KIT"], "D25")
                    return subprocess.CompletedProcess(argv, 0)
                self.assertEqual(Path(argv[1]), checker)
                self.assertEqual(argv[2], "--output")
                self.assertEqual(Path(argv[3]), out / "hil-check.json")
                self.assertEqual(argv[4:], expected_frames)
                Path(argv[3]).write_text('{"verdict":"PASS"}\n')
                return subprocess.CompletedProcess(argv, 0)

            env = dict(C_KIT="D25", C_OUT=str(out), FES_NIGHTLY_CORE="fes.menu",
                       FES_NIGHTLY_CHECKER=str(checker))
            with (patch.dict(os.environ, env, clear=True),
                  patch.object(Path, "home", return_value=root),
                  patch("subprocess.run", side_effect=fake_run)):
                runpy.run_path(str(ADAPTER))

            self.assertEqual(len(invocations), 3)
            self.assertEqual((out / "release-software.txt").read_text(), "running-software\n")
            self.assertEqual((out / "hil-check.json").read_text(), '{"verdict":"PASS"}\n')


if __name__ == "__main__":
    unittest.main()
