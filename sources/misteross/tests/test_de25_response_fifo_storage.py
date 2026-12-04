"""The pc386 board's generated response FIFO storage derivation."""
from pathlib import Path
import importlib.util
import json
import sys
import tempfile
import types
import unittest

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT))
SPEC = importlib.util.spec_from_file_location("de25_pc386_response_fifo", ROOT / "boards/de25nano/pc386/build.py")
pc386 = importlib.util.module_from_spec(SPEC)
SPEC.loader.exec_module(pc386)

AXI = """module top ();
\tsome_agent #(
\t\t.USE_MEMORY_BLOCKS           (0)
\t) another_agent (
\t\t.clk (clk)
\t);
\tqsys_top_axi_slave_ni #(
\t\t.WRITE_ACCEPTANCE_CAPABILITY (16),
\t\t.READ_ACCEPTANCE_CAPABILITY  (16),
\t\t.USE_MEMORY_BLOCKS           (0),
\t\t.SYNC_RESET                  (1)
\t) subsys_hps_f2sdram_adapter_axi4_sub_agent (
\t\t.aclk (clk)
\t);
endmodule
"""
AVALON = """module periph ();
\tsc_fifo #(
\t\t.SYMBOLS_PER_BEAT    (1),
\t\t.BITS_PER_SYMBOL     (274),
\t\t.FIFO_DEPTH          (193),
\t\t.USE_PACKETS         (1),
\t\t.EMPTY_LATENCY       (1),
\t\t.USE_MEMORY_BLOCKS   (0),
\t\t.USE_STORE_FORWARD   (0),
\t\t.MEM_TYPE            ("M20K"),
\t\t.SYNC_RESET          (1)
\t) fes_mem_cdc_s0_agent_rsp_fifo (
\t\t.clk (clk)
\t);
endmodule
"""
NAMES = ("qsys_top/altera_mm_interconnect_1920/synth/qsys_top_altera_mm_interconnect_1920_a.v",
         "peripheral_subsys/peripheral_subsys/altera_mm_interconnect_1920/synth/peripheral_subsys_altera_mm_interconnect_1920_b.v")


class ResponseFifoStorage(unittest.TestCase):
    def project(self, axi=AXI, avalon=AVALON):
        directory = Path(self.enterContext(tempfile.TemporaryDirectory()))
        for name, text in zip(NAMES, (axi, avalon)):
            path = directory / "project" / name
            path.parent.mkdir(parents=True)
            path.write_text(text)
        return directory

    def test_only_the_named_instances_switch_changes(self):
        for (_, instance, expected), text in zip(pc386.RESPONSE_FIFO_SITES, (AXI, AVALON)):
            changed = pc386.response_fifo_memory(text, instance, expected)
            before, after = text.splitlines(), changed.splitlines()
            differing = [(a, b) for a, b in zip(before, after) if a != b]
            self.assertEqual(len(before), len(after))
            self.assertEqual(len(differing), 1)
            self.assertEqual(differing[0][0].replace("(0)", "(1)"), differing[0][1])
            self.assertIn("USE_MEMORY_BLOCKS", differing[0][0])
        # The other agent in the same file keeps register storage.
        self.assertIn(".USE_MEMORY_BLOCKS           (0)\n\t) another_agent", pc386.response_fifo_memory(
            AXI, pc386.RESPONSE_FIFO_SITES[0][1], pc386.RESPONSE_FIFO_SITES[0][2]))

    def test_a_different_shape_is_refused(self):
        _, instance, expected = pc386.RESPONSE_FIFO_SITES[1]
        for old, new in ((".SYMBOLS_PER_BEAT    (1)", ".SYMBOLS_PER_BEAT    (2)"),
                         (".FIFO_DEPTH          (193)", ".FIFO_DEPTH          (65)"),
                         (".EMPTY_LATENCY       (1)", ".EMPTY_LATENCY       (0)"),
                         (".USE_MEMORY_BLOCKS   (0)", ".USE_MEMORY_BLOCKS   (1)"),
                         ("fes_mem_cdc_s0_agent_rsp_fifo", "fes_mem_cdc_s0_agent_rdata_fifo")):
            with self.subTest(old=old), self.assertRaises(ValueError):
                pc386.response_fifo_memory(AVALON.replace(old, new), instance, expected)
        with self.assertRaises(ValueError):
            pc386.response_fifo_memory(AVALON + AVALON, instance, expected)

    def test_apply_retains_the_generated_files_and_verify_reproduces_them(self):
        directory = self.project()
        receipt = pc386.apply_response_fifo_storage(directory)
        self.assertEqual(receipt["policy"], pc386.RESPONSE_FIFO_STORAGE)
        self.assertEqual(sorted(receipt["files"]), sorted(NAMES))
        for name, text in zip(NAMES, (AXI, AVALON)):
            self.assertEqual((directory / "response-fifo-originals" / name).read_text(), text)
            self.assertEqual((directory / "project" / name).read_text().count("(1)\n"), text.count("(1)\n"))
            self.assertNotEqual((directory / "project" / name).read_text(), text)
        self.assertEqual(pc386.verify_response_fifo_storage(directory), receipt)
        self.assertEqual(json.loads((directory / "response-fifo-storage.json").read_text()), receipt)
        with self.assertRaises(FileExistsError):
            pc386.apply_response_fifo_storage(directory)

    def test_registered_generation_applies_and_records_the_pc386_receipt(self):
        output = Path(self.enterContext(tempfile.TemporaryDirectory()))
        directory = output / "combined/hps"
        (directory / "generation.json").parent.mkdir(parents=True)
        (directory / "generation.json").write_text(json.dumps({"machine": {"generated": True}}))
        for name, text in zip(NAMES, (AXI, AVALON)):
            path = directory / "project" / name
            path.parent.mkdir(parents=True, exist_ok=True)
            path.write_text(text)
        registered = pc386.RegisteredBoard(types.SimpleNamespace(generate=lambda *args: None))
        registered.generate(None, output, None, None, None, None, None, None)
        receipt = pc386.verify_response_fifo_storage(directory)
        self.assertEqual(json.loads((directory / "generation.json").read_text())[
            pc386.RESPONSE_FIFO_RECEIPT], receipt)
        self.assertEqual(registered.verify_response_fifo_storage(output), receipt)

    def test_verify_refuses_a_changed_project_original_or_receipt(self):
        for target in ("project", "response-fifo-originals"):
            directory = self.project()
            pc386.apply_response_fifo_storage(directory)
            path = directory / target / NAMES[1]
            path.write_text(path.read_text().replace(".clk (clk)", ".clk (other)"))
            with self.subTest(target=target), self.assertRaises(ValueError):
                pc386.verify_response_fifo_storage(directory)
        directory = self.project()
        pc386.apply_response_fifo_storage(directory)
        path = directory / "response-fifo-storage.json"
        path.write_text(path.read_text().replace(pc386.RESPONSE_FIFO_STORAGE, "other"))
        with self.assertRaises(ValueError):
            pc386.verify_response_fifo_storage(directory)
        directory = self.project()
        pc386.apply_response_fifo_storage(directory)
        (directory / "response-fifo-originals/extra.v").write_text("")
        with self.assertRaises(ValueError):
            pc386.verify_response_fifo_storage(directory)

    def test_selection_is_the_specs(self):
        build_source = (ROOT / "boards/de25nano/pc386/build.py").read_text()
        self.assertIn(f'RESPONSE_FIFO_STORAGE = "{pc386.RESPONSE_FIFO_STORAGE}"\n', build_source)
        shared_board = (ROOT / "boards/de25nano/machine/board.py").read_text()
        self.assertNotIn("RESPONSE_FIFO_STORAGE", shared_board)
        self.assertNotIn("response_fifo_memory", shared_board)
        for other in ("pcxt", "atari-st", "spectrum"):
            self.assertNotIn("RESPONSE_FIFO_STORAGE", (ROOT / "boards/de25nano" / other / "build.py").read_text())


if __name__ == "__main__":
    unittest.main()
