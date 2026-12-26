#!/usr/bin/env python3
"""Validate and benchmark retained local checkpoints on the fixed M1 search tree."""

import argparse
from contextlib import closing
import hashlib
import json
from pathlib import Path
import platform
import random
import sys
from tempfile import TemporaryDirectory
from time import perf_counter_ns

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
from ballance.autoplay.sim import Sim
from ballance.core.nmo import Nmo, add_nmo_argument
from ballance.verify.checkpoint import FIXTURES, check_node, read_node_inventory
from ballance.verify.checkpoint_benchmark import (
    check_inventory_counts,
    confirm_misses,
    describe_misses,
    distribution,
    restore_orders,
    timing_misses,
)


def metric(sim, command):
    sim.send(command)
    line = sim.stdout.readline()
    if not line:
        raise RuntimeError(f'game ended during {command[:60]}')
    result = json.loads(line)
    snapshot = sim.receive_snapshot()
    return result, snapshot


def snapshot(sim, command):
    sim.send(command)
    return sim.receive_snapshot()


def measure(nmo, game, folder, level, sector, rows, rounds):
    nodes = []
    with closing(Sim.start(nmo, game, level, folder, sector, region=True)) as sim:
        for row in rows:
            serial = int(row['serial'])
            if row['parent']:
                sim.run('node load ' + row['parent'])
            commands = json.loads(row['commands'])
            check_node(sim, row, commands)
            stats, saved = metric(sim, f'node save {serial}')
            sim.run('node verify')
            parent = int(row['parent']) if row['parent'] else None
            if (
                stats['root_serial'] != int(rows[0]['serial'])
                or stats['parent_serial'] != parent
                or stats['input_bytes'] != len('\n'.join(commands).encode())
            ):
                raise ValueError(
                    f'L{level} S{sector} node {serial}: incorrect root, edge or input length'
                )
            start = perf_counter_ns()
            next_frame = snapshot(sim, 'step 1 1')
            stats['original_step_roundtrip_ns'] = perf_counter_ns() - start
            dirty, restored = metric(sim, f'node profile {serial}')
            dirty.pop('workspace_bytes')
            stats['unsaved_restore_phases_ns'] = dirty
            sim.run('node verify')
            start = perf_counter_ns()
            resumed_frame = snapshot(sim, 'step 1 1')
            stats['resumed_step_roundtrip_ns'] = perf_counter_ns() - start
            if restored != saved or resumed_frame != next_frame:
                raise ValueError(
                    f'L{level} S{sector} node {serial}: restore or continuation diverged'
                )
            stats.update(serial=serial, parent=row['parent'], restore_ns=[])
            stats['bytes'] = sum(
                stats[key] for key in ('engine', 'physics', 'handle', 'host', 'waves', 'geometry')
            )
            nodes.append(stats)
        by_id = {node['serial']: node for node in nodes if node['parent']}
        sim.run(f'node load {rows[0]["serial"]}')
        for order in restore_orders(by_id, rounds, level, sector):
            times, _ = metric(sim, 'node bench ' + ' '.join(map(str, order)))
            for serial, elapsed in zip(order, times['restore_ns'], strict=True):
                by_id[serial]['restore_ns'].append(elapsed)
        workspace_bytes = 0
        for serial, node in by_id.items():
            phases, _ = metric(sim, f'node profile {serial}')
            workspace_bytes = max(workspace_bytes, phases.pop('workspace_bytes'))
            node['profile_ns'] = phases
        # Exercise the saved-to-saved path with a full byte oracle after timing.
        order = list(by_id)
        random.Random((level << 16) | sector).shuffle(order)
        for serial in order:
            sim.run(f'node load {serial}')
            sim.run('node verify')
        sim.stdin.write('quit\n')
        sim.stdin.flush()
    return dict(level=level, sector=sector, workspace_bytes=workspace_bytes, nodes=nodes)


def timing_samples(sectors, root_limit_ns):
    for s in sectors:
        for node in s['nodes']:
            where = s['level'], s['sector'], node['serial'] if node['parent'] else None
            unsaved = [sum(node['unsaved_restore_phases_ns'].values())]
            if node['parent']:
                yield 'unsaved_restore_ns', *where, unsaved, 200000
                yield 'restore_ns', *where, node['restore_ns'], 200000
            else:
                yield 'root_unsaved_restore_ns', *where, unsaved, root_limit_ns


def summarize(nodes, root_limit_ns=200000):
    children = [item for item in nodes if item['parent']]
    result = {
        key: distribution([node[key] for node in children], 200000 if key == 'bytes' else None)
        for key in (
            'bytes',
            'engine',
            'physics',
            'host',
            'handle',
            'waves',
            'geometry',
            'capture_ns',
        )
    }
    result['restore_ns'] = distribution(
        [t for node in children for t in node['restore_ns']], 200000
    )
    root_times = [
        sum(node['unsaved_restore_phases_ns'].values()) for node in nodes if not node['parent']
    ]
    root_stats = distribution(root_times, root_limit_ns)
    root_stats['limit_ns'] = root_limit_ns
    root_stats['over_200us'] = sum(value > 200000 for value in root_times)
    result['root_unsaved_restore_ns'] = root_stats
    result['unsaved_restore_ns'] = distribution(
        [sum(node['unsaved_restore_phases_ns'].values()) for node in children], 200000
    )
    for key in ('original_step_roundtrip_ns', 'resumed_step_roundtrip_ns'):
        result[key] = distribution([node[key] for node in children])
    return result


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    add_nmo_argument(parser)
    parser.add_argument('--game', type=Path, required=True)
    parser.add_argument('--output', type=Path, required=True)
    parser.add_argument('--rounds', type=int, default=30)
    parser.add_argument(
        '--require-budget',
        action='store_true',
        help='fail on a node size miss, or on a root rollback, child rollback or shuffled '
        'restore miss that the same node repeats when its sector is measured again',
    )
    parser.add_argument(
        '--root-limit-us', type=int, default=200,
        help='single-frame sector root budget in microseconds (default 200)',
    )
    args = parser.parse_args()
    if args.root_limit_us <= 0:
        parser.error('--root-limit-us must be positive')
    root_limit_ns = args.root_limit_us * 1000
    if args.rounds < 1:
        parser.error('--rounds must be positive')
    groups, expected = read_node_inventory()
    results = []
    rerun = {}
    with TemporaryDirectory() as temp:

        def run(level, sector, attempt=''):
            folder = Path(temp) / f'L{level}-S{sector}{attempt}'
            rows = groups[level, sector]
            return measure(
                Nmo(args.nmo), args.game.resolve(), folder, level, sector, rows, args.rounds
            )

        for (level, sector), rows in groups.items():
            results.append(run(level, sector))
            print(
                f'Level {level} sector {sector}, {len(rows) - 1} children verified',
                file=sys.stderr,
                flush=True,
            )
        misses = timing_misses(timing_samples(results, root_limit_ns))
        print(describe_misses('Timing misses', misses), file=sys.stderr)
        if misses and args.require_budget:
            rerun = confirm_misses(
                misses,
                lambda *key: run(*key, attempt='-again'),
                lambda sectors: timing_samples(sectors, root_limit_ns),
            )
            for title in ('misses', 'repeated'):
                print(describe_misses(f'Rerun {title}', rerun[title]), file=sys.stderr)
    nodes = [node for group in results for node in group['nodes']]
    summary = summarize(nodes, root_limit_ns)
    check_inventory_counts(
        {(s['level'], s['sector']): len(s['nodes']) - 1 for s in results}, expected
    )
    report = dict(
        rounds=args.rounds,
        platform=platform.platform(),
        sample_order='root then distinct shuffled children',
        executable_sha256=hashlib.sha256(Path(Nmo(args.nmo).executable).read_bytes()).hexdigest(),
        inventory_sha256=hashlib.sha256((FIXTURES / 'nodes.csv').read_bytes()).hexdigest(),
        summary=summary,
        levels={
            level: summarize(
                [node for group in results if group['level'] == level for node in group['nodes']],
                root_limit_ns,
            )
            for level in sorted({group['level'] for group in results})
        },
        sectors=results,
        timing_misses=misses,
    )
    if rerun:
        rerun['size_misses'] = [
            dict(level=group['level'], sector=group['sector'], serial=node['serial'], bytes=node['bytes'])
            for group in rerun['sectors'] for node in group['nodes']
            if node['parent'] and node['bytes'] > 200000
        ]
        report['rerun'] = rerun
    args.output.write_text(json.dumps(report, separators=(',', ':')) + '\n')
    print(json.dumps(summary, indent=2))
    if args.require_budget and (summary['bytes']['over'] or rerun.get('size_misses') or rerun.get('repeated')):
        raise SystemExit(1)


if __name__ == '__main__':
    main()
