"""Check which Lode Runner results authorize a pass or trigger the sustained run."""
from argparse import Namespace
import fcntl
import json
from pathlib import Path
import tempfile
import unittest
from unittest.mock import patch

import kit_support
from lode_live import cli, routine_acceptance


PASS = {'verdict': 'PASS', 'frozen_control': 'WITHHELD'}
WITHHELD = {'verdict': 'WITHHELD'}


class RoutineAcceptanceTests(unittest.TestCase):
    def run_policy(self, verdicts, *, sustained=False, reused=None):
        with tempfile.TemporaryDirectory() as output:
            args = Namespace(out=Path(output), sustained=sustained)
            launches = []

            def launch(trial):
                n = len(launches) + 1
                launches.append(trial.out.name)
                capture = trial.out / 'capture'
                capture.mkdir()
                flight_id = 'flight-1' if reused == 'flight' else f'flight-{n}'
                generation = 1 if reused == 'generation' else n
                (capture / 'launch.json').write_text(json.dumps({
                    'id': 'library-session', 'flight_id': flight_id,
                    'core_package': {'generation': generation},
                }))
                return [], (104, 15)

            with patch('lode_live.lode_verdict', side_effect=verdicts):
                result = routine_acceptance(args, launch)
            return result, launches

    def test_two_milestones_pass_without_sustained_play(self):
        result, launches = self.run_policy([PASS, PASS])
        self.assertEqual((result['verdict'], result['lane']), ('PASS', 'milestone'))
        self.assertEqual(launches, ['milestone-1', 'milestone-2'])

    def test_incomplete_second_milestone_starts_two_fresh_sustained_runs(self):
        result, launches = self.run_policy([PASS, WITHHELD, PASS, PASS])
        self.assertEqual((result['verdict'], result['lane']), ('PASS', 'sustained'))
        self.assertEqual(launches, ['milestone-1', 'milestone-2', 'sustained-1', 'sustained-2'])
        self.assertEqual(result['cohorts'][0]['attempts'][1]['verdict'], 'WITHHELD')

    def test_sustained_mode_runs_the_full_lane_directly(self):
        result, launches = self.run_policy([PASS, PASS], sustained=True)
        self.assertEqual(result['lane'], 'sustained')
        self.assertEqual(launches, ['sustained-1', 'sustained-2'])

    def test_incomplete_sustained_run_withholds_acceptance(self):
        result, launches = self.run_policy([WITHHELD, WITHHELD, PASS])
        self.assertEqual(result['verdict'], 'INCONCLUSIVE')
        self.assertEqual(launches, ['milestone-1', 'sustained-1', 'sustained-2'])

    def test_failed_or_missing_frozen_control_stops_before_fallback(self):
        for result in ({'verdict': 'PASS'}, {'verdict': 'WITHHELD', 'frozen_control': 'FAIL'}):
            with self.subTest(result=result):
                final, launches = self.run_policy([result])
                self.assertEqual(final['verdict'], 'FAIL')
                self.assertEqual(launches, ['milestone-1'])

    def test_reused_flight_or_generation_is_rejected(self):
        for reused in ('flight', 'generation'):
            with self.subTest(reused=reused), self.assertRaisesRegex(RuntimeError, 'fresh flight'):
                self.run_policy([PASS, PASS], reused=reused)


class KitClaimTests(unittest.TestCase):
    def test_lock_race_keeps_existing_claim_and_returns_retryable_status(self):
        with tempfile.TemporaryDirectory() as output:
            root = Path(output)
            status = root / 'kitA-STATUS.md'
            original = '## KIT A FREE\n'
            status.write_text(original)
            args = Namespace(kit='A')
            with (root / 'kitA.lock').open('a') as lock:
                fcntl.flock(lock, fcntl.LOCK_EX | fcntl.LOCK_NB)
                with patch.multiple(kit_support, STATUS=root, LOCKS=root), self.assertRaises(kit_support.KitBusy):
                    with kit_support.kit_claim(args, 'test'):
                        self.fail('claimed a locked kit')
            self.assertEqual(status.read_text(), original)
        with patch('lode_live.main', side_effect=kit_support.KitBusy('locked')):
            self.assertEqual(cli(), 75)


if __name__ == '__main__':
    unittest.main()
