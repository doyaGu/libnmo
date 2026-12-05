#!/usr/bin/env python3
"""Verify control-pool session lifetimes at several worker widths.

Each width opens new sessions that hold, release, cancel and complete jobs and
must reclaim every handle, node and cached child.  With --inventory, every
edge of the fixed Level 1/6 tree also moves away from the worker that
published it and must reproduce the recorded world.  The sector search
comparison across widths lives in BallanceToolkit with the seeker it runs.
"""

import argparse
import hashlib
import json
import platform
import sys
import tempfile
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
from ballance.core.nmo import Nmo, add_nmo_argument
from ballance.verify.checkpoint_pool import lifecycle, migrate_inventory


def verify(args, work, report):
    nmo, game = Nmo(args.nmo), args.game.resolve()
    executable = Path(nmo.executable)
    level = game / '3D Entities' / 'Level' / f'Level_{args.level:02d}.NMO'
    digest = hashlib.sha256(executable.read_bytes()).hexdigest()
    report['inputs'].update(
        executable=str(executable),
        executable_sha256=digest,
        platform=platform.platform(),
        level_sha256=hashlib.sha256(level.read_bytes()).hexdigest(),
    )
    for width in args.workers:
        for cycle in range(args.lifecycle_cycles):
            report['lifecycles'].append(
                dict(
                    workers=width,
                    cycle=cycle + 1,
                    **lifecycle(
                        nmo,
                        game,
                        work / f'life-{width}-{cycle}',
                        args.level,
                        args.sector,
                        width,
                        args.cache,
                    ),
                )
            )
        print(f'{width} workers: {args.lifecycle_cycles} sessions reclaimed', flush=True)
    if args.inventory:
        report['inventory'] = []
        for width in args.workers:
            inventory = migrate_inventory(nmo, game, work / f'inventory-{width}', width, args.cache)
            report['inventory'].append(inventory)
            if inventory['bytes']['over']:
                raise ValueError(f'{width} workers: published node exceeds 200,000 bytes')
    if hashlib.sha256(executable.read_bytes()).hexdigest() != digest:
        raise ValueError('CLI executable changed during the session checks')
    report['passed'] = True


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    add_nmo_argument(parser)
    parser.add_argument('--game', type=Path, required=True)
    parser.add_argument('--output', type=Path, required=True, help='full session trace JSON')
    parser.add_argument(
        '--inventory', action='store_true', help='also migrate every fixed Level 1/6 edge'
    )
    parser.add_argument('--level', type=int, default=1)
    parser.add_argument('--sector', type=int, default=1)
    parser.add_argument('--cache', type=int, default=2, help='child slots per parallel worker')
    parser.add_argument(
        '--workers',
        type=int,
        nargs='+',
        default=[4, 8],
        help='parallel worker widths to check (2..32; default 4 8)',
    )
    parser.add_argument('--lifecycle-cycles', type=int, default=2)
    args = parser.parse_args()
    if min(args.level, args.sector, args.cache) < 1:
        parser.error('level, sector and cache must be positive')
    if not args.workers or any(not (2 <= w <= 32) for w in args.workers):
        parser.error('--workers entries must be between 2 and 32')
    if args.lifecycle_cycles < 2:
        parser.error('lifecycle verification requires at least two new sessions per width')
    report = dict(
        inputs=dict(
            level=args.level,
            sector=args.sector,
            parallel_cache=args.cache,
            workers=list(args.workers),
            lifecycle_cycles=args.lifecycle_cycles,
        ),
        lifecycles=[],
        passed=False,
    )
    try:
        with tempfile.TemporaryDirectory() as folder:
            verify(args, Path(folder), report)
    except (RuntimeError, OSError, ValueError) as exc:
        report['error'] = str(exc)
        print(exc, file=sys.stderr)
    finally:
        args.output.parent.mkdir(parents=True, exist_ok=True)
        args.output.write_text(json.dumps(report, separators=(',', ':')) + '\n', encoding='utf-8')
    return 0 if report['passed'] else 1


if __name__ == '__main__':
    sys.exit(main())
