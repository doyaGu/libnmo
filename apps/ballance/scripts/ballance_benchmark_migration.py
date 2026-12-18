#!/usr/bin/env python3
"""Compare cold and local continuation from identical inputs at different root frames."""

import argparse
from collections import Counter
import json
from pathlib import Path
import random
import sys
from tempfile import TemporaryDirectory

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
from ballance.core.nmo import Nmo, add_nmo_argument
from ballance.verify.checkpoint import observation_digest
from ballance.verify.checkpoint_benchmark import distribution
from ballance.verify.checkpoint_pool import sector_worker

DIRECTIONS = (1, 2, 4, 8, 5, 6, 9, 10)
ROOTS = (276, 282, 300, 320, 340, 360)


def migration_delta(before, after):
    old = before['simulation']
    new = after['simulation']
    reasons = [
        name
        for name, row in new['replay'].items()
        if row['requests'] > old['replay'].get(name, {}).get('requests', 0)
    ]
    return dict(
        imports=new['imports'] - old['imports'],
        ancestor_imports=new['ancestor_imports'] - old['ancestor_imports'],
        replayed_frames=after['replayed_frames'] - before['replayed_frames'],
        reasons=sorted(reasons),
    )


def probe(client, root, commands, end, *, require_full=False):
    child = client.request('advance', node=root, commands=commands, worker=0)
    try:
        if child['worker'] != 0:
            raise ValueError('wrong publishing worker')
        frame = child['state']['frame']
        if require_full and frame < end:
            return None
        if frame > end:
            raise ValueError('overshot the requested frame')

        def step(worker):
            result = client.request(
                'probe', node=child['node'], worker=worker, commands=['step 1 0']
            )
            if result['worker'] != worker or result['state']['frame'] != frame + 1:
                raise ValueError('wrong worker or incomplete continuation')
            return result

        local = step(0)
        before = client.request('stats')
        remote = step(1)
        delta = migration_delta(before, client.request('stats'))
        digest = observation_digest(local['state'])
        if digest != observation_digest(remote['state']):
            raise ValueError(f'cold continuation diverged at frame {frame + 1} for {commands}')
        return dict(
            frame=frame,
            parent=observation_digest(child['state']),
            child=digest,
            capture_ns=child['capture_ns'],
            bytes=child['bytes'],
            restore_ns=remote['restore_ns'],
            **delta,
        )
    finally:
        client.request('release', node=child['node'])


def sweep(nmo, game, work, *, prepare_early=False):
    samples = []
    for level in (1, 3, 12):
        reference = {}
        for start in ROOTS:
            with sector_worker(
                nmo, game, work / f'L{level}-{start}', level, 1, 2, 2, opening_frame=start
            ) as c:
                c.request('setup', command='ivp-state 1', observe=False)
                options = {'prepare_frames': 360 - start} if prepare_early and start < 360 else {}
                root = c.request('root', **options)['node']
                # The neutral prefix is split across the root, never dropped.
                prefix = [f'step {360 - start} 0'] if start < 360 else []
                for end in (365, 400, 460, 500):
                    for key in (0, 1, 4, 5, 6, 8, 9, 10):
                        record = probe(c, root, [*prefix, f'step {end - 360} {key}'], end)
                        ident = f'L{level} root {start} end {end} key {key}'
                        pair = record['frame'], record['parent'], record['child']
                        if reference.setdefault((end, key), pair) != pair:
                            raise ValueError(f'{ident}: root changed trajectory')
                        samples.append(dict(level=level, start=start, end=end, key=key, **record))
                c.request('release', node=root)
    return samples


def long_edges(nmo, game, work):
    samples = []
    stopped = []
    with sector_worker(nmo, game, work / 'long', 12, 1, 2, 2) as c:
        c.request('setup', command='ivp-state 1', observe=False)
        root = c.request('root')
        for code in random.Random(20261217).sample(range(8**4), 900):
            commands = [f'step 50 {DIRECTIONS[(code >> (3 * i)) & 7]}' for i in range(4)]
            record = probe(
                c, root['node'], commands, root['state']['frame'] + 200, require_full=True
            )
            if record is None:
                stopped.append(code)
                continue
            samples.append(dict(code=code, **record))
            if len(samples) == 100:
                break
        c.request('release', node=root['node'])
    if len(samples) != 100:
        raise ValueError('fewer than 100 complete 200-frame branches')
    return dict(
        samples=samples,
        early_stops=stopped,
        restore_ns=distribution([x['restore_ns'] for x in samples], 200_000),
        replayed_frames=sum(x['replayed_frames'] for x in samples),
    )


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    add_nmo_argument(parser)
    parser.add_argument('--game', type=Path, required=True)
    parser.add_argument('--output', type=Path, required=True)
    parser.add_argument('--prepare-early', action='store_true',
                        help='Prepare a neutral encoding baseline without advancing the search root')
    args = parser.parse_args()
    nmo = Nmo(args.nmo)
    with TemporaryDirectory() as tmp:
        roots = sweep(nmo, args.game.resolve(), Path(tmp), prepare_early=args.prepare_early)
        long = long_edges(nmo, args.game.resolve(), Path(tmp))
    result = dict(roots=roots, long_edges=long)
    if args.prepare_early:
        result['prepare_early'] = True
    args.output.write_text(json.dumps(result, indent=2) + '\n', encoding='utf-8')
    print('Root sweep', Counter(reason for row in roots for reason in row['reasons']))
    print('L12 200 frames', long['restore_ns'], 'replayed frames', long['replayed_frames'])


if __name__ == '__main__':
    main()
