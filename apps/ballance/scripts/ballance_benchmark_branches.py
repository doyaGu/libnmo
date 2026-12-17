#!/usr/bin/env python3
"""Time matched L1 branch batches against ballance-tas branch_probe.

Pass --tas-root pointing at the competitor checkout and --probe pointing at its
executable. Inputs, branch lengths and PSI counts match across engines. Root
coordinates and floating point implementations may differ. Observations are
checked within each engine, including across worker counts and optional PGO.
"""

import argparse
from collections import Counter
from contextlib import contextmanager, ExitStack
import hashlib
import itertools
import json
from pathlib import Path
import random
import struct
import subprocess
import sys
from tempfile import TemporaryDirectory
from time import perf_counter_ns
import zlib

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
from ballance.core.nmo import Nmo, add_nmo_argument
from ballance.runtime.control import launch_control
from ballance.verify.checkpoint_pool import Client

if sys.platform == 'darwin':
    from ballance_benchmark_engine import COUNTERS
else:
    COUNTERS = None

CASES = {'short': 60, 'switch': 240, 'raw': 240}
FRAMES = 300
BATCH = 64
BRANCHES = 256


def corpus(case):
    rng = random.Random(20261214)
    if case == 'raw':
        keys = (1, 2, 4, 8, 5, 6, 9, 10)
        for code in rng.sample(range(8**5), BRANCHES):
            yield [keys[(code >> (3 * i)) & 7] for i in range(5) for _ in range(60)]
    else:
        opposite = {1: 2, 2: 1, 4: 8, 8: 4, 5: 10, 10: 5, 9: 6, 6: 9}
        for keys in rng.sample(list(itertools.product(opposite, repeat=5)), BRANCHES):
            seq = []
            for k in keys:
                seq.extend([k] * 15 + [opposite[k]] * 30 + [k] * 15)
            yield seq


def ranges(prefix, seq):
    result = []
    for key, group in itertools.groupby(seq):
        end = prefix + len(list(group))
        result.append([prefix, end, key])
        prefix = end
    return result


def seed(path, hz):
    dt = struct.unpack('<f', struct.pack('<f', 1000 / hz))[0]
    prefix = 6 * hz
    # Q starts the recorded game. The neutral prefix is outside the timed interval.
    body = b''.join(
        struct.pack('<fI', dt, 64 if i == 137 else 0) for i in range(prefix + FRAMES + 1)
    )
    path.write_bytes(struct.pack('<I', len(body)) + zlib.compress(body))
    return dt, prefix


@contextmanager
def peer(exe, folder, recording, prefix, width):
    with subprocess.Popen(
        [exe, recording, str(prefix), '--threads', str(width)],
        cwd=folder,
        stdin=subprocess.PIPE,
        stdout=subprocess.PIPE,
        text=True,
    ) as proc:
        try:
            if proc.stdout.readline().strip() != 'READY':
                raise ValueError('branch_probe did not signal readiness')
            yield proc
            proc.stdin.close()
            if proc.stdout.read() or proc.wait() != 0:
                raise ValueError('unexpected branch_probe shutdown')
        finally:
            if proc.poll() is None:
                proc.kill()


def query(proc, items):
    proc.stdin.write(json.dumps(items, separators=(',', ':')) + '\n')
    proc.stdin.flush()
    return [json.loads(proc.stdout.readline()) for _ in items]


def tas_batch(proc, items):
    data = []
    for i in range(0, len(items), BATCH):
        data.extend(query(proc, items[i : i + BATCH]))
    return data, {}


def pool_batch(client, items):
    results = [None] * len(items)
    used = Counter()
    restore = rollback = 0
    for start in range(0, len(items), BATCH):
        batch = items[start : start + BATCH]
        jobs = client.request('submit_batch', items=batch)['jobs']
        pending = {job['job']: start + i for i, job in enumerate(jobs)}
        if len(pending) != len(batch):
            raise ValueError('missing or duplicate jobs')
        used.update(job['worker'] for job in jobs)
        while pending:
            for r in client.request('wait_any', jobs=list(pending))['results']:
                if not r['ok'] or 'node' in r:
                    raise ValueError(f'invalid probe result: {r}')
                results[pending.pop(r['job'])] = r['state']
                restore += r['restore_ns']
                rollback += r['rollback_ns']
    return results, dict(jobs=used, restore_ns=restore, rollback_ns=rollback)


def nmo_psi(state):
    bits = state['diag']['ivp_next_psi_time_bits']
    return struct.unpack('<d', struct.pack('<Q', bits))[0] * 66


def check(data, native, prefix):
    for r in data:
        if native:
            valid = (
                r['frame'] == prefix + FRAMES
                and r['gameplay']['deaths'] == 0
                and r['gameplay']['checkpoints'] == 0
            )
        else:
            valid = r['steps'] == FRAMES and r['lives'] == 3 and r['sector'] == 1
        if not valid or not r.get('ball'):
            raise ValueError('invalid or incomplete branch')
    if len(data) != BRANCHES:
        raise ValueError('wrong number of results')


@contextmanager
def pool(args, work, dt, width, prefix, edits, diagnostic):
    # The async protocol needs at least two lanes. Pin all single-worker jobs to lane 0.
    with launch_control(
        Nmo(args.nmo),
        args.game,
        1,
        work,
        1,
        region=True,
        pool=max(2, width),
        delta_ms=dt,
        headless_search=True,
    ) as proc:
        client = Client(proc)
        try:
            client.request('setup', command='bodies 2' if diagnostic else 'bodies 0', observe=False)
            if diagnostic:
                client.request('setup', command='ivp-state 2', observe=False)
            client.request('setup', command=f'step {prefix} 0')
            root = client.request('root')
            if root['state']['frame'] != prefix:
                raise ValueError('incomplete opening')
            items = [
                dict(
                    action='probe',
                    node=root['node'],
                    commands=[f'step {b - a} {k}' for a, b, k in branch],
                    **({'worker': 0} if width == 1 else {}),
                )
                for branch in edits
            ]
            yield client, root, items
            client.close()
        finally:
            if proc.poll() is None:
                proc.kill()


def preflight(args, folder, dt, prefix, edits, recording):
    with pool(args, folder, dt, 4, prefix, edits, True) as (client, root, items):
        responses, _ = pool_batch(client, items)
        check(responses, True, prefix)
        psi = {round(nmo_psi(s) - nmo_psi(root['state'])) for s in responses}
    with peer(args.probe, args.tas_root, recording, prefix, 4) as proc:
        base = query(proc, [dict(ranges=[], limit=prefix, pose=True, witness=True)])[0]
        requests = [dict(ranges=r, limit=prefix + FRAMES, pose=True, witness=True) for r in edits]
        responses, _ = tas_batch(proc, requests)
        check(responses, False, prefix)
        counts = {r['witness']['psi'] - base['witness']['psi'] for r in responses}
    if len(psi) != 1 or psi != counts or min(psi) <= 0:
        raise ValueError(f'PSI count mismatch: {psi} vs {counts}')
    return psi.pop()


def run_case(args, case, out):
    with TemporaryDirectory() as tmp:
        folder = Path(tmp)
        recording = folder / 'active.tas'
        dt, prefix = seed(recording, CASES[case])
        edits = [ranges(prefix, seq) for seq in corpus(case)]
        psi = preflight(args, folder / 'preflight', dt, prefix, edits, recording)
        digests = {}
        requests = [dict(ranges=r, limit=prefix + FRAMES, pose=True) for r in edits]
        for width in args.workers:
            with ExitStack() as stack:
                client, root, items = stack.enter_context(
                    pool(args, folder / str(width), dt, width, prefix, edits, False)
                )
                runners = {'nmo': (pool_batch, client, items, client.process.pid)}
                for name, path in [('tas', args.probe), ('pgo', args.pgo)]:
                    if path:
                        proc = stack.enter_context(
                            peer(path, args.tas_root, recording, prefix, width)
                        )
                        runners[name] = (tas_batch, proc, requests, proc.pid)
                orders = list(itertools.permutations(runners))
                for rep in range(args.rounds + 1):
                    order = orders[(rep - 1) % len(orders)]
                    for name in order:
                        func, worker, batch, pid = runners[name]
                        before = COUNTERS.read(pid) if COUNTERS else None
                        start = perf_counter_ns()
                        data, stats = func(worker, batch)
                        ns = perf_counter_ns() - start
                        after = COUNTERS.read(pid) if COUNTERS else None
                        if before and after:
                            stats.update({k: after[k] - before[k] for k in before})
                        native = name == 'nmo'
                        check(data, native, prefix)
                        if native:
                            if len(stats['jobs']) != width:
                                raise ValueError('unused worker')
                            if (
                                client.request('restore', node=root['node'])['state']
                                != root['state']
                            ):
                                raise ValueError('root changed after probes')
                        digest = hashlib.sha256(
                            json.dumps(data, sort_keys=True, separators=(',', ':')).encode()
                        ).hexdigest()
                        if digests.setdefault(native, digest) != digest:
                            raise ValueError(f'{name} diverged at {width} workers, round {rep}')
                        row = dict(
                            case=case,
                            workers=width,
                            round=rep,
                            warmup=rep == 0,
                            order=order,
                            engine=name,
                            hz=CASES[case],
                            branches=BRANCHES,
                            length=FRAMES,
                            psi_per_branch=psi,
                            ns=ns,
                            fps=round(BRANCHES * FRAMES * 1e9 / ns),
                            digest=digest,
                            **stats,
                        )
                        print(json.dumps(row), file=out, flush=True)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    add_nmo_argument(parser)
    parser.add_argument('--game', type=Path, required=True)
    parser.add_argument('--tas-root', type=Path, required=True)
    parser.add_argument('--probe', type=Path, required=True)
    parser.add_argument('--pgo', type=Path)
    parser.add_argument('--workers', type=int, nargs='+', default=[1, 4, 6, 8, 16])
    parser.add_argument('--cases', nargs='+', choices=CASES, default=list(CASES))
    parser.add_argument('--rounds', type=int, default=8)
    parser.add_argument('--output', type=Path, required=True, help='new JSONL file')
    args = parser.parse_args()
    if (
        args.rounds < 1
        or any(w < 1 or w > 32 for w in args.workers)
        or len(set(args.workers)) != len(args.workers)
    ):
        parser.error('use positive rounds and distinct worker counts from 1 to 32')
    args.game = args.game.resolve()
    args.probe = args.probe.resolve()
    if args.pgo:
        args.pgo = args.pgo.resolve()
    with args.output.open('x', encoding='utf-8') as out:
        for case in args.cases:
            run_case(args, case, out)


if __name__ == '__main__':
    main()
