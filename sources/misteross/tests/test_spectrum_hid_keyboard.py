"""Exercise HID key state to the Spectrum matrix in synthesizable RTL."""
from pathlib import Path
import os
import shutil
import subprocess
import tempfile
import unittest

from scripts.sim_fes_spectrum import WAIVERS

ROOT = Path(__file__).resolve().parents[1]
VERILATOR = shutil.which(os.environ.get('VERILATOR', 'verilator'))


@unittest.skipUnless(VERILATOR, 'requires Verilator')
class SpectrumKeyboardHidTest(unittest.TestCase):
    def test_punctuation_types_symbol_shift_chords(self):
        with tempfile.TemporaryDirectory(prefix='spectrum-hid-') as directory:
            command = [VERILATOR, '--cc', '--exe', '--build', '-j', '2', '-Wall',
                       *(f'-Wno-{name}' for name in WAIVERS),
                       '--top-module', 'spectrum_keyboard', '--Mdir', directory,
                       '-GSTABLE_CYCLES=20', '-CFLAGS', '-std=c++17 -O2',
                       str(ROOT / 'cores/fes-spectrum/rtl/spectrum_keyboard.v'),
                       str(ROOT / 'cores/fes-spectrum/sim/keyboard_tb.cpp')]
            result = subprocess.run(command, capture_output=True, text=True, timeout=90)
            self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
            result = subprocess.run([str(Path(directory) / 'Vspectrum_keyboard')],
                                    capture_output=True, text=True, timeout=30)
            self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
            self.assertIn('PASS Spectrum HID:', result.stdout)


if __name__ == '__main__':
    unittest.main()
