"""Regression checks for the resource fixture's motherboard boundary."""
import re
import unittest

from boards.de25nano.pcp5.fit_shell import HERE, MODULE, fixture, pc


class BoundaryTests(unittest.TestCase):
    def test_engine_arms_differ_only_by_constant_pair_selection(self):
        top = MODULE / "cores/fes-pcp5/rtl/pcp5_cached_exec.sv"
        core = {top.name: top.read_bytes()}
        scalar, scalar_declarations = fixture("scalar", core)
        paired, paired_declarations = fixture("paired", core)
        self.assertEqual(scalar.count(b".pair_enable(1'b0)"), 1)
        self.assertEqual(scalar.replace(b".pair_enable(1'b0)", b".pair_enable(1'b1)"), paired)
        self.assertEqual(scalar_declarations, paired_declarations)
        self.assertIn(b".av_rdata(ddr_readdata)", scalar)
        self.assertIn(b".av_wait(ddr_waitrequest)", scalar)

    def test_drives_or_observes_every_connected_dynamic_port(self):
        board_path = MODULE / "cores/fes-pc386/rtl/pc386_system.sv"
        source = re.sub(r"//[^\n]*", "", board_path.read_text())
        start = source.index("fes_i386_cpu #(")
        instance = source[source.index(" cpu (", start):source.index("\n    );", start)]
        connections = dict(re.findall(r"\.(\w+)\(([^()]+)\)", instance))
        body = re.sub(r"//[^\n]*", "", (HERE / "shell_boundary.svh").read_text())
        header = (MODULE / pc.dx.CPU_UPSTREAM).read_text().split("\n);", 1)[0]
        port_names = set(re.findall(r"^\s*(?:input|output)\s+logic\s+(?:\[[^\n]+?\]\s+)?(\w+)\s*(?:,|$)",
                                    re.sub(r"//[^\n]*", "", header), re.M))
        self.assertTrue({"ddr_writedata", "ddr_readdata", "arch_eip"} <= connections.keys())
        self.assertTrue(connections.keys() <= port_names)
        for port, expression in connections.items():
            # Reset architectural state, memory geometry and FPU identity are
            # compile-time constants. NMI is wired low on this motherboard.
            if port.startswith("init_") or (port, expression) in {
                ("ram_top", "7'd16"), ("nmi", "1'b0"), ("x87_present", "x87_present")
            }:
                continue
            with self.subTest(port=port):
                self.assertRegex(body, r"\b" + port + r"\b")


if __name__ == "__main__":
    unittest.main()
