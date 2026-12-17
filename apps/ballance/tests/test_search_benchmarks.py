"""Check benchmark invariants without requiring game assets."""

from pathlib import Path
import sys
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / 'scripts'))
from ballance_benchmark_migration import migration_delta
from ballance_benchmark_search import summarize


class MigrationTest(unittest.TestCase):
    def test_only_new_replay_requests_count(self):
        def stats(count, replay):
            return dict(
                replayed_frames=count * 30,
                simulation=dict(imports=3, ancestor_imports=count, replay=replay),
            )

        before = stats(1, {'topology': {'requests': 1}})
        after = stats(2, {'topology': {'requests': 1}, 'unmapped': {'requests': 1}})
        self.assertEqual(
            migration_delta(before, after),
            dict(imports=0, ancestor_imports=1, replayed_frames=30, reasons=['unmapped']),
        )


class SearchTest(unittest.TestCase):
    def setUp(self):
        self.report = dict(
            sector_completed=True,
            missed=0,
            status='passed',
            frame=12,
            replay_ok=True,
            replay_frame=12,
            replay_deaths=0,
            solve_ms=4,
            replay_ms=2,
            commands=['step 10 0', 'step 2 1'],
        )

    def test_route_digest_is_ordered_and_independent_of_timings(self):
        digest = summarize(self.report)['commands_sha256']
        self.report['solve_ms'] = 10
        self.assertEqual(summarize(self.report)['commands_sha256'], digest)
        self.report['commands'].reverse()
        self.assertNotEqual(summarize(self.report)['commands_sha256'], digest)

    def test_reject_incomplete_or_divergent_replays(self):
        for key, value in [
            ('missed', 1),
            ('replay_ok', False),
            ('replay_frame', 13),
            ('replay_deaths', 1),
            ('commands', []),
        ]:
            with self.subTest(key=key), self.assertRaises(ValueError):
                summarize({**self.report, key: value})
