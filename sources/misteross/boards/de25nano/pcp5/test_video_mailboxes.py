"""Focused test of the actual high-clock motherboard derivation and RAM binding."""
from pathlib import Path
import subprocess
import tempfile
import unittest

from boards.de25nano.pc386 import derive as pc386
from boards.de25nano.pcp5 import video_mailboxes

HERE = Path(__file__).resolve().parent
RTL = HERE.parents[2] / "cores/fes-pc386/rtl"


class VideoMailboxTests(unittest.TestCase):
    def test_flattened_ram_ports_require_the_two_board_clocks(self):
        netlist = b"""
    pcp5_cdc_ram #(.W(32'sd64)) pixel_counts_payload (.wr_clk(pixel_clk), .rd_clk(clk));
    pcp5_cdc_ram #(.W(32'sd34)) machine_presenter_fetch_payload (.wr_clk(pixel_clk), .rd_clk(clk));
"""
        video_mailboxes.check_netlist(netlist)
        with self.assertRaisesRegex(ValueError, "width or clocks changed"):
            video_mailboxes.check_netlist(netlist.replace(b".rd_clk(clk)", b".rd_clk(pixel_clk)"))

    def test_native_ram_report_requires_width_and_two_clocks(self):
        header = "; Name ; Type ; Mode ; Clock Mode ; Port A Depth ; Port A Width ; Port B Depth ; Port B Width ; M20K blocks ;\n"
        report = "; Fitter RAM Summary ;\n" + header + "".join(
            f"; board|system|{name}|data_store|RAM ; M20K ; Simple Dual Port ; Dual Clocks ; 2 ; {width} ; 2 ; {width} ; 1.000 ;\n"
            for name, width in (("pixel_counts_payload", 64), ("machine_presenter_fetch_payload", 34)))
        self.assertEqual(len(video_mailboxes.fit_evidence(report)), 2)
        with self.assertRaisesRegex(ValueError, "intended dual-clock M20K"):
            video_mailboxes.fit_evidence(report.replace("Dual Clocks", "Single Clock", 1))
        with self.assertRaisesRegex(ValueError, "intended dual-clock M20K"):
            video_mailboxes.fit_evidence(report.replace("; 34 ;", "; 32 ;", 1))

    def test_async_status_and_presenter_fetch(self):
        rtl = {name: (HERE / name).read_bytes() for name in video_mailboxes.RTL}
        system, _ = pc386.retarget_system((RTL / "pc386_system.sv").read_bytes())
        presenter, _ = pc386.retarget_presenter_loaded((RTL / "pc386_presenter.sv").read_bytes())
        result = video_mailboxes.derive({"pc386_system.sv": system, "pc386_presenter.sv": presenter}, rtl)
        self.assertIn(b"pcp5_status_snapshot #(.W(64)) pixel_counts (", result["pc386_system.sv"])
        with tempfile.TemporaryDirectory() as directory:
            path = Path(directory)
            derived = path / "pc386_presenter.sv"
            derived.write_bytes(result[derived.name])
            run = subprocess.run(
                ["verilator", "--binary", "--timing", "--assert", "--top-module", "video_mailboxes_tb",
                 "-Wno-fatal", "-j", "2", "--Mdir", str(path / "obj"),
                 *(str(HERE / name) for name in video_mailboxes.RTL), str(derived),
                 str(RTL / "pc386_ram.sv"), str(HERE / "video_mailboxes_tb.sv")],
                text=True, capture_output=True, timeout=60)
            self.assertEqual(run.returncode, 0, run.stderr)
            run = subprocess.run([str(path / "obj/Vvideo_mailboxes_tb")], text=True,
                                 capture_output=True, timeout=15)
            self.assertEqual(run.returncode, 0, run.stdout + run.stderr)
            self.assertIn("video mailbox PASS", run.stdout)


if __name__ == "__main__":
    unittest.main()
