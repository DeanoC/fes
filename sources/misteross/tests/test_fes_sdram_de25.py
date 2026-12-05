# SPDX-License-Identifier: GPL-2.0-or-later
"""The DE25 SDRAM timing in RTL matches the cited part table (#2451 S3).

fes_sdram_de25's defaults are the de25-board composite. The RTL cannot read
parts.toml, so this keeps the copies equal, and checks the managed RAM
tester's machine clock against the composite's CAS 2 minimum period and the
PHY's rounded-down period.
"""
import re
import unittest
from pathlib import Path

from scripts.sim_fes_sdram import cas_for, load_parts

ROOT = Path(__file__).resolve().parents[1]
PHY = ROOT / "cores/fes-common/rtl/sdram/fes_sdram_de25.v"
AVALON = ROOT / "cores/fes-common/rtl/sdram/fes_sdram_de25_avalon.v"
TESTER = ROOT / "boards/de25nano/ramtest/managed/fes_de25_ramtest_standard.v"
MACHINE = ROOT / "boards/de25nano/machine/board.py"
TIMES = {"T_RCD_PS": "t_rcd_ps", "T_RP_PS": "t_rp_ps", "T_RAS_PS": "t_ras_ps",
         "T_RC_PS": "t_rc_ps", "T_RRD_PS": "t_rrd_ps", "T_WR_PS": "t_wr_ps",
         "T_RFC_PS": "t_rfc_ps", "T_MRD_PS": "t_mrd_ps", "T_MRD_CK": "t_mrd_ck",
         "T_REFI_PS": "refi_ps", "T_INIT_PS": "t_init_ps"}


class FesSdramDe25Test(unittest.TestCase):
    def setUp(self):
        self.parts, self.boards = load_parts()

    def test_phy_defaults_are_the_board_composite(self):
        text = PHY.read_text()
        part = self.parts["de25-board"]
        for name, key in TIMES.items():
            with self.subTest(name=name):
                found = re.search(rf"parameter integer {name} = (\d+),", text)
                self.assertIsNotNone(found)
                self.assertEqual(int(found.group(1)), part[key])

    def test_phy_matches_the_board_and_part_wiring(self):
        text = PHY.read_text()
        board = self.boards["de25-board"]
        part = self.parts["de25-board"]
        self.assertIn(f".CS_COUNT({board['cs_count']}), .CS_BROADCAST({board['cs_broadcast']})", text)
        self.assertIn(f".DQM_ON_ADDR({board['dqm_on_addr']})", text)
        self.assertIn(f".INIT_CKE_LOW({part['init_cke_low']})", text)
        emrs = part["emrs"]
        self.assertIn(f".EMRS(1), .EMRS_BA(2'b{emrs['ba']:02b}), .EMRS_VALUE(13'd{emrs['value']})", text)

    def test_tester_clock_is_inside_the_composite(self):
        hz = int(re.search(r"^MACHINE_HZ = (\d+)$", MACHINE.read_text(), re.M).group(1))
        clk_ps = 10**12 // hz
        tester = TESTER.read_text()
        self.assertIn(f"fes_sdram_de25_avalon #(.CLK_PS({clk_ps})", tester)
        # CAS 2 is the PHY's default, and the composite allows it at this period.
        self.assertIn("parameter integer CAS = 2,", PHY.read_text())
        self.assertEqual(cas_for(self.parts["de25-board"], clk_ps), 2)
        # The power-up wait the tester asks for meets the part's.
        cycles = int(re.search(r"SDRAM_POWERUP_CYCLES = (\d+)", tester).group(1))
        self.assertGreaterEqual(cycles * clk_ps, self.parts["de25-board"]["t_init_ps"])

    def test_wrapper_passes_the_power_up_wait_in_clocks(self):
        self.assertIn(".T_INIT_PS(POWERUP_CYCLES * CLK_PS)", AVALON.read_text())


if __name__ == "__main__":
    unittest.main()
