"""Tests for opt-in DE25-Nano HDMI TX / I2C schema-8 profile & build option validation."""
import copy
import importlib.util
import json
from pathlib import Path
import unittest

ROOT = Path(__file__).resolve().parents[1]


def _load_build():
    path = ROOT / 'platform/embedded/tamago/build.py'
    spec = importlib.util.spec_from_file_location('fes_tamago_build_hdmi_test', path)
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


def _shipped_sd_profile():
    return json.loads((ROOT / 'platform/embedded/nano/sd-profile.json').read_text())


def _display_profile():
    p = _shipped_sd_profile()
    p['sd_control'] = None
    p['sd_input_clock_hz'] = 0
    p['display'] = {
        'base': 0x94000000,
        'size': 4 << 20,
        'width': 1280,
        'height': 720,
        'stride': 5120,
        'format': 'xrgb8888',
        'lifetime': 'boot',
        'firmware_artifact_sha256': 'a' * 64,
    }
    p['handoff']['display_platform_ready'] = True
    return p


def _routed(profile, bus=0):
    p = copy.deepcopy(profile)
    p['hdmi_i2c'] = {'owner': 'hps-i2c', 'bus': bus, 'fpga_i2c_excluded': True}
    return p


class TamagoHDMIBuildOptionTests(unittest.TestCase):
    def test_shipped_sd_profile_and_schema8_hdmi_i2c_validation(self):
        build = _load_build()
        shipped = _shipped_sd_profile()
        # Shipped 14-key sd-profile.json passes schema-8 and rejects opt-in --hdmi-bus.
        build.profile_constants(shipped)
        self.assertEqual(build.hdmi_option('fpgaload', shipped, True, True, None, 0, '', False), (None, 0, '', False))
        with self.assertRaises(ValueError):
            build.hdmi_option('fpgaload', shipped, True, True, 0, 0, '', False)

        # Full schema-8 profile with explicit hdmi_i2c=None succeeds, and stays dormant for --hdmi-bus.
        with_none = copy.deepcopy(shipped)
        with_none['hdmi_i2c'] = None
        build.profile_constants(with_none)
        with self.assertRaises(ValueError):
            build.hdmi_option('fpgaload', with_none, True, True, 0, 0, '', False)

        # Full schema-8 routed profiles succeed end-to-end through BOTH profile_constants and hdmi_option.
        routed_sd = _routed(shipped, bus=4)
        self.assertEqual(len(build.profile_constants(routed_sd)), 9)
        self.assertEqual(
            build.hdmi_option('fpgaload', routed_sd, True, True, 4, 100_000_000, '0X3D', True),
            (4, 100_000_000, '0x3d', True),
        )

        routed_disp = _routed(_display_profile(), bus=0)
        self.assertEqual(len(build.profile_constants(routed_disp)), 9)
        self.assertEqual(
            build.hdmi_option('display', routed_disp, False, False, 0, 0, '', False),
            (0, 0, '', False),
        )

        # Invalid hdmi_i2c blocks or unknown extra schema keys fail profile_constants directly.
        bad_profiles = [
            {},
            {'owner': 'hps-i2c', 'bus': 0, 'fpga_i2c_excluded': True, 'extra': 1},
            {'owner': 'fpga-i2c', 'bus': 0, 'fpga_i2c_excluded': True},
            {'owner': 'hps-i2c', 'bus': -1, 'fpga_i2c_excluded': True},
            {'owner': 'hps-i2c', 'bus': 5, 'fpga_i2c_excluded': True},
            {'owner': 'hps-i2c', 'bus': True, 'fpga_i2c_excluded': True},
            {'owner': 'hps-i2c', 'bus': 0, 'fpga_i2c_excluded': False},
        ]
        for hdmi_cfg in bad_profiles:
            with self.subTest(hdmi_i2c=hdmi_cfg):
                p = copy.deepcopy(shipped)
                p['hdmi_i2c'] = hdmi_cfg
                with self.assertRaises(ValueError):
                    build.profile_constants(p)

        unknown_key = copy.deepcopy(shipped)
        unknown_key['unexpected_extra'] = True
        with self.assertRaises(ValueError):
            build.profile_constants(unknown_key)

    def test_hdmi_option_rejects_bad_programs_flags_and_mismatches(self):
        build = _load_build()
        routed0 = _routed(_shipped_sd_profile(), bus=0)
        bad_cases = [
            ('probe', routed0, True, True, 0, 0, '', False),
            ('fpgaload', routed0, False, True, 0, 0, '', False),
            ('fpgaload', routed0, True, False, 0, 0, '', False),
            ('display', routed0, False, False, None, 100_000_000, '', False),
            ('display', routed0, False, False, None, 0, '0x39', False),
            ('display', routed0, False, False, None, 0, '', True),
            ('display', _routed(_display_profile(), bus=-1), False, False, -1, 0, '', False),
            ('display', _routed(_display_profile(), bus=5), False, False, 5, 0, '', False),
            ('display', routed0, False, False, True, 0, '', False),
            ('display', routed0, False, False, 0, 1_000_000, '', False),
            ('display', routed0, False, False, 0, 400_000_001, '', False),
            ('display', routed0, False, False, 0, True, '', False),
            ('display', routed0, False, False, 0, 0, '0x38', False),
            ('display', routed0, False, False, 0, 0, 'nothex', False),
            ('display', routed0, False, False, 0, 0, '', 'yes'),
            ('fpgaload', _routed(_shipped_sd_profile(), bus=1), True, True, 0, 0, '', False),
        ]
        for args in bad_cases:
            with self.subTest(args=args):
                with self.assertRaises(ValueError):
                    build.hdmi_option(*args)

    def test_hdmi_profile_constants_fail_closed_unless_routed(self):
        build = _load_build()
        shipped = _shipped_sd_profile()
        disabled = {
            'profileHDMII2CEnabled': False,
            'profileHDMII2COwner': '',
            'profileHDMII2CBus': -1,
            'profileHDMII2CFPGAExcluded': False,
        }
        self.assertEqual(build.hdmi_profile_constants(shipped), disabled)

        with_none = copy.deepcopy(shipped)
        with_none['hdmi_i2c'] = None
        self.assertEqual(build.hdmi_profile_constants(with_none), disabled)

        routed = _routed(shipped, bus=2)
        self.assertEqual(
            build.hdmi_profile_constants(routed),
            {
                'profileHDMII2CEnabled': True,
                'profileHDMII2COwner': 'hps-i2c',
                'profileHDMII2CBus': 2,
                'profileHDMII2CFPGAExcluded': True,
            },
        )

        malformed_cases = [
            {'owner': 'fpga-i2c', 'bus': 0, 'fpga_i2c_excluded': True},
            {'owner': 'hps-i2c', 'bus': 0, 'fpga_i2c_excluded': False},
            {'owner': 'hps-i2c', 'bus': 5, 'fpga_i2c_excluded': True},
            {'owner': 'hps-i2c', 'bus': -1, 'fpga_i2c_excluded': True},
            {'owner': 'hps-i2c', 'bus': 0, 'fpga_i2c_excluded': True, 'extra': 1},
        ]
        for cfg in malformed_cases:
            with self.subTest(hdmi_i2c=cfg):
                p = copy.deepcopy(shipped)
                p['hdmi_i2c'] = cfg
                self.assertEqual(build.hdmi_profile_constants(p), disabled)


if __name__ == '__main__':
    unittest.main()
