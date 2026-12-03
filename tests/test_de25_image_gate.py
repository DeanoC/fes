import importlib.util
import tempfile
import unittest
from pathlib import Path
from types import SimpleNamespace
from unittest import mock


ROOT = Path(__file__).resolve().parents[1]
SPEC = importlib.util.spec_from_file_location('de25_image_gate', ROOT / 'scripts/powerboat/de25-image-gate.py')
gate_module = importlib.util.module_from_spec(SPEC)
SPEC.loader.exec_module(gate_module)

A = 'a' * 64
B = 'b' * 64
BUNDLE = 'c' * 64


class FakeGate(gate_module.Gate):
    """Drive settle() through scripted appliance, software and agent replies."""

    def __init__(self, out, replies):
        args = SimpleNamespace(out=Path(out), revision='0' * 40, pr='test')
        super().__init__(args)
        self.bundle = BUNDLE
        self.replies = list(replies)
        self.current = None

    def _next(self):
        if self.replies:
            self.current = self.replies.pop(0)
        return self.current

    def appliance(self):
        return self._next()['update']

    def software(self):
        return self.current['software']

    def agent(self, path):
        return self.current['lease'] if path == '/v1/kit/lease' else {'ready': self.current.get('ready', True)}


def reply(image=A, good=A, trial=False, pending=None, lease='free', selected=BUNDLE, active=BUNDLE, ready=True):
    return {'update': {'boot_id': 'boot', 'image_sha256': image, 'good': good, 'trial': trial, 'pending': ''},
            'software': {'selected': selected, 'active_bundle': active, 'pending': pending},
            'lease': {'state': lease}, 'ready': ready}


class SettleTests(unittest.TestCase):
    def setUp(self):
        self.directory = tempfile.TemporaryDirectory()
        self.addCleanup(self.directory.cleanup)
        patcher = mock.patch.object(gate_module.time, 'sleep', lambda _: None)
        patcher.start()
        self.addCleanup(patcher.stop)

    def test_waits_for_post_confirm_refresh_then_settles(self):
        gate = FakeGate(self.directory.name, [
            reply(trial=True),
            reply(pending={'phase': 'applying'}, lease='busy', ready=False),
            reply(),
        ])
        status, _ = gate.settle('g2', A, gate_module.time.monotonic())
        self.assertEqual(status['good'], A)
        observations = (Path(self.directory.name) / 'out/g2-observations.json').read_text()
        self.assertIn('applying', observations)

    def test_blocked_refresh_fails_at_once_as_issue_1469(self):
        gate = FakeGate(self.directory.name, [
            reply(pending={'phase': 'blocked', 'reason': 'candidate failed; recovery failed'}),
            reply(),
        ])
        with self.assertRaisesRegex(gate_module.GateError, 'fenced'):
            gate.settle('g2', A, gate_module.time.monotonic())
        self.assertEqual(len(gate.replies), 1, 'settle kept waiting after a blocked operation')

    def test_recovery_required_lease_fails(self):
        gate = FakeGate(self.directory.name, [reply(lease='recovery-required')])
        with self.assertRaisesRegex(gate_module.GateError, 'recovery-required'):
            gate.settle('g2', A, gate_module.time.monotonic())

    def test_wrong_image_or_bundle_never_settles(self):
        for bad in (reply(image=B, good=B), reply(trial=True), reply(active='d' * 64)):
            with self.subTest(bad=bad):
                gate = FakeGate(self.directory.name, [bad])
                with mock.patch.object(gate_module, 'SETTLE_SECONDS', 0.05):
                    with self.assertRaisesRegex(gate_module.GateError, 'did not settle'):
                        gate.settle('g1', A, gate_module.time.monotonic())


class SnapshotSyncTests(unittest.TestCase):
    def setUp(self):
        self.directory = tempfile.TemporaryDirectory()
        self.addCleanup(self.directory.cleanup)
        patcher = mock.patch.object(gate_module.time, 'sleep', lambda _: None)
        patcher.start()
        self.addCleanup(patcher.stop)

    def gate(self, outcomes):
        gate = FakeGate(self.directory.name, [])
        calls = []

        def snapshot(name):
            calls.append(name)
            outcome = outcomes.pop(0)
            if isinstance(outcome, Exception):
                raise outcome
            return outcome
        gate.snapshot = snapshot
        return gate, calls

    def test_waits_for_host_to_follow_cold_reset_boot(self):
        stale = gate_module.GateError('host and kernel disagree on boot ID')
        gate, calls = self.gate([stale, stale, {'boot_id': 'fallback'}])
        self.assertEqual(gate.synced_snapshot('after.json'), {'boot_id': 'fallback'})
        self.assertEqual(len(calls), 3)

    def test_other_snapshot_errors_fail_at_once(self):
        gate, calls = self.gate([gate_module.GateError('J8G identity mismatch in snapshot'), {'boot_id': 'x'}])
        with self.assertRaisesRegex(gate_module.GateError, 'identity mismatch'):
            gate.synced_snapshot('after.json')
        self.assertEqual(len(calls), 1)

    def test_boot_disagreement_that_never_clears_fails(self):
        stale = gate_module.GateError('host and kernel disagree on boot ID')
        gate, _ = self.gate([stale] * 1000)
        with mock.patch.object(gate_module, 'HOST_SYNC_SECONDS', 0):
            with self.assertRaisesRegex(gate_module.GateError, 'disagree on boot ID'):
                gate.synced_snapshot('after.json')


if __name__ == '__main__':
    unittest.main()
