"""Native checkpoint pool protocol and the common sector opening used in validation."""

from contextlib import contextmanager
import json
import os
import sys
import time
from time import perf_counter_ns

from ballance.autoplay.pool import PoolConnection
from ballance.runtime.control import launch_control, steer_from
from ballance.verify.checkpoint import observation_digest, read_node_inventory
from ballance.verify.checkpoint_benchmark import (
    check_inventory_counts,
    distribution,
    windows_peak_working_set,
)


class Client(PoolConnection):
    """Also collect the benchmark process high-water mark through shutdown."""

    peak_rss = None

    def request(self, op, *, expected_error=None, **args):
        if expected_error is None:
            return super().request(op, **args)
        reply = self.exchange(op, **args)
        if reply['ok'] or reply.get('error') != expected_error:
            raise ValueError(f'{op}: expected {expected_error}, received {reply}')
        return reply

    def close(self):
        if sys.platform == 'win32':
            self.peak_rss = windows_peak_working_set(self.process.pid)
        super().close()

    def reap(self):
        if hasattr(os, 'wait4'):
            _, status, usage = os.wait4(self.process.pid, 0)
            self.process.returncode = os.waitstatus_to_exitcode(status)
            self.peak_rss = usage.ru_maxrss * (1 if sys.platform == 'darwin' else 1024)
        return self.process.wait()


@contextmanager
def sector_worker(nmo, game, folder, level, sector, workers=1, cache=None, *, opening_frame=None):
    with launch_control(
        nmo,
        game,
        level,
        folder,
        sector,
        region=True,
        pool=workers,
        pool_cache=cache,
    ) as process:
        worker = Client(process)
        try:
            target = steer_from(sector) if opening_frame is None else opening_frame
            frame = worker.request('setup')['state']['frame']
            while frame < target:
                state = worker.request('setup', command=f'step {target - frame} 0')['state']
                if state['frame'] <= frame:
                    raise ValueError('opening made no progress')
                frame = state['frame']
            if opening_frame is not None and frame != target:
                raise ValueError(f'expected root frame {target}, reached {frame}')
            worker.request('setup', command='bodies 2', observe=False)
            yield worker
            worker.close()
        finally:
            if process.poll() is None:
                process.kill()
                process.wait()


def migrate_inventory(nmo, game, folder, workers, cache):
    """Move every edge of the fixed Level 1/6 tree away from its publishing worker."""
    groups, expected = read_node_inventory()
    sectors = []
    for (level, sector), rows in groups.items():
        parents = {}
        samples = []
        with sector_worker(
            nmo, game, folder / f'L{level}S{sector}', level, sector, workers, cache
        ) as client:
            client.request('setup', command='ivp-state 1', observe=False)
            for row in rows:
                serial, parent = int(row['serial']), row['parent']
                if parent:
                    handle, owner = parents[int(parent)]
                    target = (owner + 1 + serial % (workers - 1)) % workers
                    start = perf_counter_ns()
                    reply = client.request(
                        'advance', node=handle, worker=target, commands=json.loads(row['commands'])
                    )
                    elapsed = perf_counter_ns() - start
                    if reply['worker'] != target:
                        raise ValueError(f'L{level} S{sector} node {serial}: wrong worker')
                    samples.append(
                        dict(
                            serial=serial,
                            worker=target,
                            bytes=reply['bytes'],
                            restore_ns=reply['restore_ns'],
                            roundtrip_ns=elapsed,
                        )
                    )
                else:
                    target = 0
                    reply = client.request('root')
                if observation_digest(reply['state']) != row['state_sha256']:
                    raise ValueError(f'L{level} S{sector} node {serial}: migrated world diverged')
                parents[serial] = reply['node'], target
            stats = client.request('stats')
            for handle, _ in parents.values():
                client.request('release', node=handle)
        sectors.append(
            dict(
                level=level, sector=sector, children=samples, stats=stats, peak_rss=client.peak_rss
            )
        )
    check_inventory_counts(
        {(s['level'], s['sector']): len(s['children']) for s in sectors}, expected
    )
    sizes = distribution([node['bytes'] for s in sectors for node in s['children']], 200_000)
    if not any(s['stats']['evictions'] for s in sectors) or not any(
        s['stats']['replayed_edges'] or s['stats'].get('simulation', {}).get('imports')
        for s in sectors
    ):
        raise ValueError(
            f'{workers} workers: the inventory did not exercise migration and eviction'
        )
    return dict(workers=workers, cache_capacity=cache, bytes=sizes, sectors=sectors)


def reclaimed_stats(client):
    deadline = time.monotonic() + 10
    while True:
        stats = client.request('stats')
        if not stats['pending_reclaims']:
            return stats
        if time.monotonic() > deadline:
            pending = stats['pending_reclaims']
            raise ValueError(f'physical node reclamation stalled with {pending} nodes pending')
        time.sleep(0.01)


def lifecycle(nmo, game, folder, level, sector, workers, cache):
    with sector_worker(nmo, game, folder, level, sector, workers, cache) as client:
        client.request('setup', command='ivp-state 1', observe=False)
        root = client.request('root')['node']
        baseline = client.request('stats')
        phases = {}
        for cancel in (False, True):
            leaf = client.request('advance', node=root, commands=['step 1 1'], worker=0)['node']
            job = client.request(
                'submit',
                action='advance',
                node=leaf,
                commands=['step 1 0'],
                worker=1,
                held=True,
            )['job']
            client.request('release', node=leaf)
            client.request('restore', node=leaf, expected_error='stale_node')
            held = client.request('stats')
            if (held['handles'], held['logical_nodes'], held['jobs'], held['held']) != (
                baseline['handles'],
                baseline['logical_nodes'] + 1,
                baseline['jobs'] + 1,
                1,
            ):
                raise ValueError('held job did not retain its released source')
            if cancel:
                client.request('cancel', job=job)
                client.request('wait', job=job, expected_error='stale_job')
            else:
                client.request('start', job=job)
                result = client.request('wait', job=job)
                expected = client.request(
                    'probe',
                    node=root,
                    commands=['step 1 1', 'step 1 0'],
                    worker=0,
                )
                if result['state'] != expected['state']:
                    raise ValueError('accepted job lost its released source')
                client.request('release', node=result['node'])
            final = reclaimed_stats(client)
            for key in (
                'handles',
                'logical_nodes',
                'jobs',
                'held',
                'queued',
                'running',
                'completed',
                'cache_bytes',
                'cached_nodes',
            ):
                if final[key] != baseline[key]:
                    raise ValueError(f'{key} not reclaimed after {"cancel" if cancel else "wait"}')
            phases['cancel' if cancel else 'complete'] = dict(held=held, reclaimed=final)
        if final['cancelled'] != baseline['cancelled'] + 1:
            raise ValueError('cancelled job was not counted')
        client.request('release', node=root)
        released = client.request('stats')
        if released['handles'] != 0:
            raise ValueError('session still owns caller handles')
    return dict(
        baseline=baseline, phases=phases, released=released, peak_process_bytes=client.peak_rss
    )
