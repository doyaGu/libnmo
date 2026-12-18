"""Check benchmark invariants without requiring game assets."""

from pathlib import Path
import sys
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / 'scripts'))
from ballance_benchmark_branches import corpus, pool_batch, ranges
from ballance_benchmark_migration import migration_delta
from ballance_benchmark_search import require_same_route, summarize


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

    def test_worker_matrix_rejects_command_or_frame_drift(self):
        first = dict(summarize(self.report), level=1, sector=1, workers=1, repeat=0)
        later = dict(first, workers=16, repeat=1, solve_ms=1)
        require_same_route(first, later)
        for field, value in [('frame', 13), ('commands_sha256', 'different')]:
            with self.subTest(field=field), self.assertRaisesRegex(ValueError, field):
                require_same_route(first, {**later, field: value})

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


class BranchTest(unittest.TestCase):
    def test_controls_and_encoded_ranges(self):
        self.assertEqual(list(corpus('short')), list(corpus('switch')))
        for case in ('short', 'raw'):
            samples = list(corpus(case))
            self.assertEqual(len(set(map(tuple, samples))), 256)
            for seq in samples:
                self.assertEqual(len(seq), 300)
                cursor = 360
                for start, end, key in ranges(cursor, seq):
                    self.assertEqual(start, cursor)
                    self.assertEqual(seq[start - 360 : end - 360], [key] * (end - start))
                    cursor = end
                self.assertEqual(cursor, 660)

    def test_restore_submission_order(self):
        class Reverse:
            def request(self, op, **args):
                if op == 'submit_batch':
                    return dict(jobs=[dict(job=21, worker=0), dict(job=42, worker=1)])
                return dict(
                    results=[
                        dict(job=j, state=j, ok=True, rollback_ns=2, restore_ns=1)
                        for j in reversed(args['jobs'])
                    ]
                )

        results, stats = pool_batch(Reverse(), [{}, {}])
        self.assertEqual(results, [21, 42])
        self.assertEqual(stats['restore_ns'], 2)
        self.assertEqual(stats['rollback_ns'], 4)
