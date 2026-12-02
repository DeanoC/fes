import io
from pathlib import Path
import tarfile
import tempfile
import unittest

from scripts import de25_conformance  # Adds the sibling scripts directory to sys.path.
from scripts import de25_pc386_smoke as smoke


class Pc386SmokeTests(unittest.TestCase):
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
                self.assertEqual(smoke.package_model(package, "head", f"fes.pc386-{model}"), model)
                with self.assertRaisesRegex(RuntimeError, "disagrees"):
                    smoke.package_model(package, "head", "fes.pc386-other")
                with self.assertRaisesRegex(RuntimeError, "revision"):
                    smoke.package_model(package, "base", f"fes.pc386-{model}")


class QuakeBenchmarkTests(unittest.TestCase):
    def test_quake_ready_waits_for_engine_console(self):
        self.assertFalse(smoke.quake_console_ready("C:\\>quake +echo benchready"))
        self.assertFalse(smoke.quake_console_ready("toggleconsole +echo benchready"))
        self.assertTrue(smoke.quake_console_ready("BEN CHREADY — = ir |"))
        self.assertFalse(smoke.quake_console_ready("benchreadyx"))

    def test_finished_demo_is_bound_to_a_full_screen_console_command(self):
        lines = ["benchready ", "]toggleconsole;timedemo demo1", "Playing demo from demo1.dem.",
                 "969 frames 48.4 seconds 20.0 fps"]
        self.assertTrue(smoke.bound_console_demo("\n".join(lines)))
        for invalid in (lines[:1] + ["]timedemo demo1"] + lines[2:], lines + lines[2:],
                        [lines[1], lines[0], *lines[2:]], [*lines[:2], lines[-1]]):
            self.assertFalse(smoke.bound_console_demo("\n".join(invalid)))
        self.assertEqual(de25_conformance.key_tap(smoke.DOS_KEYS[";"]), (0x1033, 0))

    def test_inputs_differ_only_by_sound(self):
        self.assertEqual(smoke.QUAKE_COMMAND.split(), [
            "quake", "-condebug", "-nosound", "-nocdaudio", "+exec", "mode0.cfg", "+timedemo", "demo1"])
        self.assertEqual(smoke.QUAKE_COMMAND.replace(" -nosound", ""), smoke.QUAKE_SOUND_ON)

    def test_sound_requires_guest_sb2_and_post_run_dma(self):
        header = "Using DMA channel 1\nVersion 2 SB startup\n"
        dma = "   0 stereo\n4096 samples\n 8 samplebits\n11025 speed\n"
        valid = header + "]soundinfo\n" + dma
        self.assertEqual(smoke.benchmark.sound_info(valid)["speed"], 11025)
        for bad in (header + dma, valid.replace("11025", "0"), valid.replace("channel 1", "channel 5"),
                    valid.replace("0 stereo", "1 stereo"), valid.replace("]soundinfo", "]unknown")):
            with self.subTest(bad=bad), self.assertRaises(ValueError):
                smoke.benchmark.sound_info(bad)

    def test_free_dos_clock_wraps_and_refuses_drift(self):
        first = b"Current time is 11:59:13.37 pm"
        last = b"Current time is 12:00:48.01 am"
        self.assertEqual(smoke.benchmark.clock_calibration(first, last, 95.7)["guest_seconds"], 95)
        for start, end, wall in ((first, last, 99), (first, last, 2), (b"27:00:00", last, 95),
                                 (first, b"invalid", 95)):
            with self.subTest(start=start), self.assertRaises(ValueError):
                smoke.benchmark.clock_calibration(start, end, wall)

    def test_performance_requires_two_unambiguous_scores(self):
        row = {"frames": 969, "seconds": 48.4, "fps": 20.0, "mode": "320x200"}
        row.update(game_id="first", guest_console_command=smoke.benchmark.CONSOLE_DEMO, loud_windows=80,
                   soundinfo={"samplebits": 8, "samples": 4096, "speed": 11025, "stereo": 0},
                   clock_calibration={"host_seconds": 95.6})
        row["host_timedemo_upper_seconds"] = 48.44
        repeat = {**row, "game_id": "second"}
        self.assertTrue(smoke.benchmark.met_target([row, repeat]))
        self.assertFalse(smoke.benchmark.met_target([row, row]))
        self.assertFalse(smoke.benchmark.met_target([row]))
        for change in ({"frames": 968}, {"seconds": 48.5}, {"fps": 19.9}, {"mode": "640x480"},
                       {"host_timedemo_upper_seconds": 48.6}, {"host_timedemo_upper_seconds": 0}, {"loud_windows": 0},
                       {"soundinfo": {}}, {"guest_console_command": "timedemo demo1"}, {"clock_calibration": {}}):
            with self.subTest(change=change):
                self.assertFalse(smoke.benchmark.met_target([row, {**repeat, **change}]))
