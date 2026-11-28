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


def _routed_profile(bus=0):
    return {'hdmi_i2c': {'owner': 'hps-i2c', 'bus': bus, 'fpga_i2c_excluded': True}}


class TamagoHDMIBuildOptionTests(unittest.TestCase):
    def test_hdmi_option_validation(self):
        build = _load_build()
        # Default (no --hdmi-* flags) succeeds with any/absent profile.
        self.assertEqual(build.hdmi_option('probe', None, False, False, None, 0, '', False), (None, 0, '', False))
        self.assertEqual(build.hdmi_option('display', {}, False, False, None, 0, '', False), (None, 0, '', False))

        # Valid opt-in with routed HPS-I2C profile and FPGA I2C owner excluded.
        self.assertEqual(
            build.hdmi_option('display', _routed_profile(0), False, False, 0, 0, '', False),
            (0, 0, '', False),
        )
        self.assertEqual(
            build.hdmi_option('fpgaload', _routed_profile(4), True, True, 4, 100_000_000, '0X3D', True),
            (4, 100_000_000, '0x3d', True),
        )

        # Reject invalid programs, partial/out-of-range flags, or unrouted/FPGA-owned profiles.
        routed0 = _routed_profile(0)
        bad_cases = [
            ('probe', routed0, True, True, 0, 0, '', False),
            ('fpgaload', routed0, False, True, 0, 0, '', False),
            ('fpgaload', routed0, True, False, 0, 0, '', False),
            ('display', routed0, False, False, None, 100_000_000, '', False),
            ('display', routed0, False, False, None, 0, '0x39', False),
            ('display', routed0, False, False, None, 0, '', True),
            ('display', _routed_profile(-1), False, False, -1, 0, '', False),
            ('display', _routed_profile(5), False, False, 5, 0, '', False),
            ('display', routed0, False, False, True, 0, '', False),
            ('display', routed0, False, False, 0, 1_000_000, '', False),
            ('display', routed0, False, False, 0, 400_000_001, '', False),
            ('display', routed0, False, False, 0, True, '', False),
            ('display', routed0, False, False, 0, 0, '0x38', False),
            ('display', routed0, False, False, 0, 0, 'nothex', False),
            ('display', routed0, False, False, 0, 0, '', 'yes'),
            # Profile capability enforcement:
            ('display', None, False, False, 0, 0, '', False),
            ('display', {}, False, False, 0, 0, '', False),
            ('display', {'hdmi_i2c': None}, False, False, 0, 0, '', False),
            ('display', {'hdmi_i2c': {'owner': 'fpga-i2c', 'bus': 0, 'fpga_i2c_excluded': True}}, False, False, 0, 0, '', False),
            ('display', {'hdmi_i2c': {'owner': 'hps-i2c', 'bus': 1, 'fpga_i2c_excluded': True}}, False, False, 0, 0, '', False),
            ('display', {'hdmi_i2c': {'owner': 'hps-i2c', 'bus': 0, 'fpga_i2c_excluded': False}}, False, False, 0, 0, '', False),
            ('display', {'hdmi_i2c': {'owner': 'hps-i2c', 'bus': 0}}, False, False, 0, 0, '', False),
        ]
        for args in bad_cases:
            with self.subTest(args=args):
                with self.assertRaises(ValueError):
                    build.hdmi_option(*args)


if __name__ == '__main__':
    unittest.main()
