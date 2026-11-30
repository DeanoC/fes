# SPDX-License-Identifier: GPL-2.0-or-later
"""The DE10 SDRAM timing in RTL matches the cited part tables.

fes_sdram_de10's defaults are the de10-addon composite, and the RAM tester's
167 MHz build uses the Etron EM63B165TS-6 numbers. The RTL cannot read
parts.toml, so this keeps the copies equal and checks each rate's CAS latency
and period against the part's minimum clock period, and its capture phase
against the read return the PHY derives from the part's tAC and tOH.
"""
import re
import unittest
from pathlib import Path

from scripts.sim_fes_sdram import cas_for, load_parts

ROOT = Path(__file__).resolve().parents[1]
WRAPPER = ROOT / "cores/fes-common/rtl/sdram/fes_sdram_de10.v"
TOP = ROOT / "cores/fes-ramtest/rtl/top.v"
PLL = ROOT / "cores/fes-ramtest/rtl/ram_pll.v"
TIMES = {"T_RCD_PS": "t_rcd_ps", "T_RP_PS": "t_rp_ps", "T_RAS_PS": "t_ras_ps",
         "T_RC_PS": "t_rc_ps", "T_RRD_PS": "t_rrd_ps", "T_WR_PS": "t_wr_ps",
         "T_RFC_PS": "t_rfc_ps", "T_MRD_PS": "t_mrd_ps", "T_MRD_CK": "t_mrd_ck",
         "T_REFI_PS": "refi_ps", "T_INIT_PS": "t_init_ps"}


class FesSdramDe10Test(unittest.TestCase):
    def setUp(self):
        self.parts, _boards = load_parts()

    def test_wrapper_defaults_are_the_addon_composite(self):
        text = WRAPPER.read_text()
        part = self.parts["de10-addon"]
        for name, key in TIMES.items():
            with self.subTest(name=name):
                found = re.search(rf"parameter integer {name} = (\d+),", text)
                self.assertIsNotNone(found)
                self.assertEqual(int(found.group(1)), part[key])
        # The read window: the latest access at either CAS latency, the hold.
        access = re.search(r"parameter integer T_AC_PS = (\d+),", text)
        hold = re.search(r"parameter integer T_OH_PS = (\d+),", text)
        self.assertEqual(int(access.group(1)), max(part["t_ac_ps"].values()))
        self.assertEqual(int(hold.group(1)), part["t_oh_ps"])

    def test_tester_167_mhz_uses_etron_6(self):
        text = TOP.read_text()
        etron, composite = self.parts["etron-em63b165ts-6"], self.parts["de10-addon"]
        overrides = re.findall(r"\.(T_[A-Z_]+_PS)\(RAM_ETRON_6 \? (\d+) : (\d+)\)", text)
        self.assertTrue(overrides)
        for name, fast, slow in overrides:
            with self.subTest(name=name):
                self.assertEqual(int(fast), etron[TIMES[name]])
                self.assertEqual(int(slow), composite[TIMES[name]])
        # Every timing the two tables disagree on is overridden.
        differing = {name for name, key in TIMES.items() if etron[key] != composite[key]}
        self.assertEqual(differing, {name for name, _fast, _slow in overrides})

    def test_each_rate_is_inside_its_part(self):
        text = TOP.read_text()
        board = int(re.search(r"parameter integer BOARD_RETURN_PS = (\d+),",
                              WRAPPER.read_text()).group(1))
        table = dict((int(mhz), int(ps)) for mhz, ps in
                     re.findall(r"RAM_RATE_MHZ == (\d+) \? (\d+)", text))
        pll = PLL.read_text()
        rates = {int(mhz): (freq, phase) for mhz, freq, phase in re.findall(
            r"RAM_MHZ_(\d+)\n`define RAM_PLL_MHZ \d+\n`define RAM_PLL_FREQ \"([\d.]+) MHz\"\n"
            r"`define RAM_PLL_CAPTURE \"(\d+) ps\"", pll)}
        self.assertEqual(set(table), set(rates))
        for mhz, clk_ps in table.items():
            with self.subTest(mhz=mhz):
                # The period is the true period rounded down.
                self.assertLessEqual(clk_ps, 10**6 / mhz + 15)
                part = self.parts["etron-em63b165ts-6" if mhz == 167 else "de10-addon"]
                cas = 2 if clk_ps >= 10000 else 3
                self.assertEqual(cas, cas_for(part, clk_ps))
                # The capture phase is the read return modulo the period:
                # the board round trip plus the middle of tAC..tOH at this CAS.
                frequency, phase = rates[mhz]
                self.assertAlmostEqual(10**6 / float(frequency), clk_ps, delta=1.0)
                read_return = board + (part["t_ac_ps"][str(cas)] + part["t_oh_ps"]) // 2
                # A phase within 3 ns of the next edge moves back to 3 ns.
                self.assertEqual(int(phase), min(read_return % clk_ps, clk_ps - 3000))

    def test_tester_read_return_matches_the_phy(self):
        top, wrapper = TOP.read_text(), WRAPPER.read_text()
        board = int(re.search(r"parameter integer BOARD_RETURN_PS = (\d+),", wrapper).group(1))
        self.assertIn(f"RAM_BOARD_RETURN_PS = {board};", top)
        self.assertIn(".BOARD_RETURN_PS(RAM_BOARD_RETURN_PS)", top)
        fast, slow = map(int, re.search(r"RAM_T_AC_PS = RAM_ETRON_6 \? (\d+) : (\d+);", top).groups())
        self.assertEqual(fast, self.parts["etron-em63b165ts-6"]["t_ac_ps"]["3"])
        self.assertEqual(slow, max(self.parts["de10-addon"]["t_ac_ps"].values()))

if __name__ == "__main__":
    unittest.main()
