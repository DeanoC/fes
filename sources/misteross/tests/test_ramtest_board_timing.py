import unittest

from scripts.ramtest_board_timing import EXPECTED_PATHS, GROUPS, covered, read_binding, tester_binding


class ReadBindingTest(unittest.TestCase):
    def test_tester_takes_the_word_two_capture_edges_after_its_launch(self):
        # READ at edge 0, chip samples at 1.5, CL2 word launched at chip
        # edge 2.5, pad capture at 4.5 (10.75 ns board return at 100 MHz).
        self.assertEqual(tester_binding(), 2)

    def test_kit_a_failing_capture_is_one_edge_earlier(self):
        # The 3.5-clock capture that failed on Kit A at 100 MHz (#2451 S2).
        self.assertEqual(read_binding(10000, 2, 750, 6000, 2500), 1)

    def test_capture_phase_not_on_a_chip_edge(self):
        # 50 MHz: chip edges at 10 ns phase, capture at 15 ns; edges after
        # the 50 ns launch are 55 and 75 ns.
        self.assertEqual(read_binding(20000, 2, 10750, 6000, 2500), 2)


class CoverageTest(unittest.TestCase):
    def result(self, paths=None, unconstrained=()):
        rows = {("c", g, k): {"paths": EXPECTED_PATHS[g] if paths is None else paths,
                              "slack_ns": 1.0 if paths != 0 else None}
                for g in GROUPS for k in ("setup", "hold")}
        return {"corners": ["c"], "rows": rows, "unconstrained_sdram": list(unconstrained)}

    def test_every_group_timed(self):
        self.assertTrue(covered(self.result()))

    def test_a_group_without_paths_fails_coverage(self):
        self.assertFalse(covered(self.result(paths=0)))

    def test_a_group_missing_or_gaining_one_path_fails_coverage(self):
        for group in GROUPS:
            for kind in ("setup", "hold"):
                for delta in (-1, 1):
                    with self.subTest(group=group, kind=kind, delta=delta):
                        result = self.result()
                        result["rows"][("c", group, kind)]["paths"] += delta
                        self.assertFalse(covered(result))

    def test_an_unconstrained_sdram_port_fails_coverage(self):
        self.assertFalse(covered(self.result(unconstrained=["SDRAM_A[0]"])))


if __name__ == "__main__":
    unittest.main()
