#!/usr/bin/env python3
"""Measure Toolkit sector solves and independent replay with a fixed worker matrix.

Wall times are not a scaling curve when the retained routes or search budgets
differ. Keep the raw Toolkit reports and ordered command digests for comparison.
"""

import argparse
import hashlib
import json
from pathlib import Path
import subprocess
import sys
from tempfile import TemporaryDirectory
from time import perf_counter_ns

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
from ballance.core.nmo import Nmo, add_nmo_argument


def summarize(report):
    if (
        not report['sector_completed']
        or report['missed']
        or report['status'] != 'passed'
        or not report['replay_ok']
        or report['replay_deaths'] != 0
        or report['frame'] != report['replay_frame']
        or not report['commands']
    ):
        raise ValueError('incomplete sector or inconsistent independent replay')
    return dict(
        solve_ms=report['solve_ms'],
        replay_ms=report['replay_ms'],
        frame=report['frame'],
        commands_sha256=hashlib.sha256(json.dumps(report['commands']).encode()).hexdigest(),
    )


def solve(args, level, sector, width, repeat):
    stem = args.output / f'L{level}S{sector}-w{width}-r{repeat}'
    report = stem.with_suffix('.json')
    with TemporaryDirectory() as work, stem.with_suffix('.log').open('x') as log:
        cmd = [
            args.btk,
            'tas',
            'solve',
            str(level),
            '--sector',
            str(sector),
            '--last',
            str(sector),
            '--workers',
            str(width),
            '--backend',
            'pool',
            '--work',
            work,
            '--nmo',
            args.nmo,
            '--game',
            args.game,
            '--out',
            report,
        ]
        start = perf_counter_ns()
        subprocess.run(cmd, stdout=log, stderr=subprocess.STDOUT, check=True)
        elapsed = perf_counter_ns() - start
    data = summarize(json.loads(report.read_text(encoding='utf-8')))
    return dict(level=level, sector=sector, workers=width, repeat=repeat, wall_ns=elapsed, **data)


def require_same_route(reference, row):
    for field in ('frame', 'commands_sha256'):
        if reference[field] != row[field]:
            raise ValueError(
                f"L{row['level']} S{row['sector']} changed {field} between "
                f"{reference['workers']} workers repeat {reference['repeat']} and "
                f"{row['workers']} workers repeat {row['repeat']}"
            )


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    add_nmo_argument(parser)
    parser.add_argument('--btk', default='btk')
    parser.add_argument('--game', type=Path, required=True)
    parser.add_argument('--output', type=Path, required=True, help='new directory for raw reports')
    parser.add_argument('--workers', type=int, nargs='+', default=[1, 4, 6, 8, 16])
    parser.add_argument('--repeat', type=int, default=1)
    parser.add_argument(
        '--require-identical', action='store_true',
        help='require the same ordered commands and final frame across worker counts and repeats',
    )
    args = parser.parse_args()
    if (
        args.repeat < 1
        or any(w < 1 or w > 32 for w in args.workers)
        or len(set(args.workers)) != len(args.workers)
    ):
        parser.error('use a positive repeat count and distinct worker counts from 1 to 32')
    args.nmo = Nmo(args.nmo).executable
    args.game = args.game.resolve()
    args.output = args.output.resolve()
    args.output.mkdir(parents=True, exist_ok=False)
    with (args.output / 'samples.jsonl').open('x', encoding='utf-8') as out:
        for level, sector in [(1, 1), (3, 1), (6, 2)]:
            reference = None
            for repeat in range(args.repeat):
                for width in reversed(args.workers) if repeat % 2 else args.workers:
                    row = solve(args, level, sector, width, repeat)
                    print(json.dumps(row), file=out, flush=True)
                    if args.require_identical:
                        if reference is None:
                            reference = row
                        else:
                            require_same_route(reference, row)
                    print(
                        f'L{level} S{sector} {width} workers',
                        row['solve_ms'],
                        row['commands_sha256'][:12],
                        flush=True,
                    )


if __name__ == '__main__':
    main()
