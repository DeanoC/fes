"""The executable fit and Verilator use the same board and CPU connections."""
import importlib.util
from pathlib import Path
import tempfile
import unittest

from boards.de25nano.pcp5 import fit_boot as boot, fit_shell as fit, lean


class BootTests(unittest.TestCase):
    def test_sim_and_physical_motherboard_equivalence(self):
        path = fit.MODULE / "cores/fes-pcp5/sim/at_system.py"
        spec = importlib.util.spec_from_file_location("pcp5_fit_sim_comparison", path)
        sim = importlib.util.module_from_spec(spec)
        spec.loader.exec_module(sim)
        with tempfile.TemporaryDirectory() as temp:
            directory = Path(temp)
            sim_files = {path.name: path for path in sim.sources(directory / "simulation")}
            standard = sim.board.derived_sources(directory / "base")
            files = {derived.name: derived.read_bytes() for derived in standard.values()}
            files["pc386_dma2_registers.sv"] = sim_files["pc386_dma2_registers.sv"].read_bytes()
            files[fit.pc.DX_READ_CACHE] = b"unused"
            keys = [fit.pc.DERIVE] + [fit.pc.MISTEROSS + "cores/fes-pc386/rtl/" + name
                                     for name in ("pc386_system.sv", "pc386_rtc.sv")]
            sources = {k: (fit.MODULE.parents[1] / k).read_bytes() for k in keys}
            cpu = {"pcp5_at_cpu.sv": sim_files["pcp5_at_cpu.sv"].read_bytes()}
            digests = {}

            def elaborate(_, files, model, old_declaration):
                self.assertNotIn(fit.pc.DX_READ_CACHE, files)
                self.assertNotIn(b"shell_stimulus", old_declaration)
                self.assertIn(b"(* blackbox *) module pcp5_at_cpu #(", files["pcp5_at_cpu_decl.sv"])
                for name, digest in digests.items():
                    self.assertEqual(fit.sha(sim_files[name].read_bytes()), digest, name)
                return b"  pcp5_at_cpu #()", {}

            boot.boot_netlist(sources, files, fit.MODEL, b"module fes_i486dx_cpu #(parameter X=0)(input logic clk\n);\nendmodule\n",
                              connect=sim.at_machine.connect, bus=sim.at_machine.CONNECTION.read_bytes(), core=cpu,
                              lean_configure=lean.configure, elaborate=elaborate, derivations=digests)
            self.assertEqual(set(digests), {"pc386_system.sv", "pc386_machine.sv", "pc386_rtc.sv",
                                            "pc386_at_core.sv", "pc386_presenter.sv", "pc386_dma2_registers.sv"})


if __name__ == "__main__":
    unittest.main()
