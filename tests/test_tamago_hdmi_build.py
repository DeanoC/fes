"""Tests for opt-in DE25-Nano HDMI TX / I2C build option validation."""
import importlib.util
from pathlib import Path
import unittest

ROOT = Path(__file__).resolve().parents[1]


def _load_build():
    path = ROOT / 'platform/embedded/tamago/build.py'
    spec = importlib.util.spec_from_file_location('fes_tamago_build_hdmi_test', path)
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


class TamagoHDMIBuildOptionTests(unittest.TestCase):
    def test_hdmi_option_validation(self):
        build = _load_build()
        self.assertEqual(build.hdmi_option('probe', False, False, None, 0, '', False), (None, 0, '', False))
        self.assertEqual(build.hdmi_option('display', False, False, 0, 0, '', False), (0, 0, '', False))
        self.assertEqual(build.hdmi_option('fpgaload', True, True, 4, 100_000_000, '0X3D', True), (4, 100_000_000, '0x3d', True))

        bad_cases = [
            ('probe', True, True, 0, 0, '', False),
            ('fpgaload', False, True, 0, 0, '', False),
            ('fpgaload', True, False, 0, 0, '', False),
            ('display', False, False, None, 100_000_000, '', False),
            ('display', False, False, None, 0, '0x39', False),
            ('display', False, False, None, 0, '', True),
            ('display', False, False, -1, 0, '', False),
            ('display', False, False, 5, 0, '', False),
            ('display', False, False, True, 0, '', False),
            ('display', False, False, 0, 1_000_000, '', False),
            ('display', False, False, 0, 400_000_001, '', False),
            ('display', False, False, 0, True, '', False),
            ('display', False, False, 0, 0, '0x38', False),
            ('display', False, False, 0, 0, 'nothex', False),
            ('display', False, False, 0, 0, '', 'yes'),
        ]
        for args in bad_cases:
            with self.subTest(args=args):
                with self.assertRaises(ValueError):
                    build.hdmi_option(*args)


if __name__ == '__main__':
    unittest.main()
