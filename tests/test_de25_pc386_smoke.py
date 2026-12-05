import io
from pathlib import Path
import tarfile
import tempfile
import unittest
from unittest.mock import Mock, call, patch

from scripts import de25_conformance  # Adds the sibling scripts directory to sys.path.
from scripts import de25_pc386_smoke as smoke


class Pc386SmokeTests(unittest.TestCase):
    def test_dos_command_clears_input_without_changing_normal_command(self):
        run = smoke.Smoke.__new__(smoke.Smoke)
        run.keys = Mock()
        with patch.object(smoke.time, "sleep"):
            run.dos_command("cls")
            run.command("quit")
        self.assertEqual(run.keys.call_args_list, [
            call("escape"), call("c", "l", "s", "enter"), call("q", "u", "i", "t", "enter"),
        ])

    def test_quake_console_does_not_clear_dos_input_until_after_exit(self):
        run = smoke.Smoke.__new__(smoke.Smoke)
        run.entry = Mock(return_value="bench")
        run.boot = Mock()
        run.dos_command = Mock()
        run.command = Mock()
        run.keys = Mock()
        run.wait_for = Mock(return_value={})
        run.record = Mock()
        run.stop = Mock()
        with patch.object(smoke.time, "sleep"):
            run.quake()
        self.assertEqual(run.command.call_args_list, [call("vid_describecurrentmode"), call("quit")])
        self.assertEqual(run.dos_command.call_args_list, [
            call("cd marks"), call("cd quakes"), call(smoke.QUAKE_COMMAND), call("cls"),
            call(r"type id1\qconsole.log"),
        ])
        run.keys.assert_called_once_with("y")

    def test_timedemo_requires_complete_consistent_result_and_mode(self):
        score = "969 frames 122.6 seconds   7.9 fps"
        mode = "\nlvid_describecurrentmode\n320x200"
        self.assertEqual(smoke.timedemo_result(score + mode),
                         {"frames": 969, "seconds": 122.6, "fps": 7.9, "mode": "320x200"})
        self.assertIsNone(smoke.timedemo_result(score))
        self.assertIsNone(smoke.timedemo_result("320x200\n" + score + mode.replace("320x200", "640x480")))
        for text in ("6 frames 1.0 seconds 6.0 fps", "969 frames 123.6 seconds 7.9 fps",
                     "969 frames 0.0 seconds 7.9 fps", "969 frames 122.6 seconds"):
            with self.subTest(text=text):
                self.assertIsNone(smoke.timedemo_result(text + mode))

    def test_timedemo_completion_uses_frame_count_and_elapsed_time(self):
        self.assertTrue(smoke.timedemo_visible("969 FRAMES 116, 25 SECONDS 8. 3 FPS /"))
        self.assertTrue(smoke.timedemo_visible("969 frames 122.6 seconds 7.9 fps"))
        self.assertFalse(smoke.timedemo_visible("96 frames 10.1 seconds 9.5 fps"))
        self.assertFalse(smoke.timedemo_visible("969 frames"))
        self.assertIsNone(smoke.timedemo_result("969 frames 116.2 seconds"))

    def test_model_is_bound_to_package_manifest(self):
        for model, description in (("486sx", "Standard DE25 pc386: CPU as a 486SX (I486 = 1)"),
                                   ("486dx", "Standard DE25 pc386: the i486DX (387 on)")):
            with self.subTest(model=model), tempfile.TemporaryDirectory() as tmp:
                package = Path(tmp) / "test.fcore"
                content = (f'[core]\nid = "fes.pc386"\ndescription = "{description}"\n'
                           '[target]\nplatform = "de25_nano"\n[build]\nrevision = "head"\n').encode()
                with tarfile.open(package, "w") as archive:
                    member = tarfile.TarInfo("manifest.toml")
                    member.size = len(content)
                    archive.addfile(member, io.BytesIO(content))
                self.assertEqual(smoke.package_contract(package, "head", f"fes.pc386-{model}"), (model, False))
                with self.assertRaisesRegex(RuntimeError, "disagrees"):
                    smoke.package_contract(package, "head", "fes.pc386-other")
                with self.assertRaisesRegex(RuntimeError, "revision"):
                    smoke.package_contract(package, "base", f"fes.pc386-{model}")

    def test_only_fixed_read_only_capture_views_with_no_setup_fd(self):
        maps = ("reader 22 456\n"
                "00100000-00700000 r--s 00a00000 00:01 123 [anon_inode:fes-de25-window]\n"
                "00800000-00811000 r--s 01005000 00:01 123 [anon_inode:fes-de25-window]\n")
        self.assertEqual(smoke.capture_views(maps)["start_ticks"], 456)
        for wrong in ("", maps.replace("r--s", "rw-s"), maps + "fd anon_inode:fes-de25-window\n",
                      maps.replace("01005000", "00000000"), maps + "reader 30 543\n"):
            with self.subTest(wrong=wrong), self.assertRaises(RuntimeError):
                smoke.capture_views(wrong)
