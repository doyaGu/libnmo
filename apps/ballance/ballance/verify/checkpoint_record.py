"""Record the checkpoint reference data again after an intended physics change.

The key tapes and the search tree's commands stay as they are. Every trace and
node observation comes from a fresh world on the ordinary backend, played from
frame zero, so the checkpoint backends can be compared with it.
"""

from __future__ import annotations

import csv
import hashlib
import io
import json
from collections.abc import Callable, Iterable, Sequence
from concurrent.futures import ThreadPoolExecutor
from contextlib import closing
from pathlib import Path
from tempfile import TemporaryDirectory
from zipfile import ZIP_DEFLATED, ZipFile, ZipInfo

from ..autoplay.sim import Sim
from ..core.nmo import Nmo
from .checkpoint import BODY, FIXTURES, HEADER, INDEX, observation, observation_digest

END_OF_FRAME = INDEX.pack(0xFFFFFFFF)
NODE_FIELDS = (
    'level',
    'sector',
    'serial',
    'parent',
    'frame',
    'bodies',
    'commands',
    'state_sha256',
)


class TraceWriter:
    """Encode observations as the sparse trace read_frames() reads, and digest them."""

    def __init__(self) -> None:
        self.data = bytearray()
        self.digest = hashlib.sha256()
        self.frames = 0
        self._slots: list[bytes] = []

    def add(self, header: Sequence[int], rows: dict[int, bytes]) -> None:
        packed = HEADER.pack(*header)
        slots = list(rows.values())
        self.data += packed
        for index, row in enumerate(slots):
            if index >= len(self._slots) or self._slots[index] != row:
                self.data += INDEX.pack(index) + row
        self.data += END_OF_FRAME
        self._slots = slots
        self.digest.update(packed)
        for entity in sorted(rows):
            self.digest.update(rows[entity])
        self.frames += 1


def record_route(nmo: Nmo, game: Path, work: Path, route: str, tape: bytes) -> TraceWriter:
    level, _, sector = route.removeprefix('level-').partition('-s')
    trace = TraceWriter()
    with closing(Sim.open(nmo, game, int(level), work, int(sector or 1))) as sim:
        for frame in range(len(tape) + 1):
            sim.send(f'step 1 {tape[frame - 1]}' if frame else 'ivp-state 1')
            header, rows = observation(sim.receive_snapshot())
            if header[0] != frame:
                raise ValueError(f'{route}: expected frame {frame}, got {header[0]}')
            trace.add(header, rows)
    return trace


def command_histories(rows: Iterable[dict]) -> list[list[str]]:
    """The commands that lead from the opening of its sector to each node."""
    histories: dict[tuple[str, str, str], list[str]] = {}
    result = []
    for row in rows:
        before = histories[row['level'], row['sector'], row['parent']] if row['parent'] else []
        history = before + json.loads(row['commands'])
        histories[row['level'], row['sector'], row['serial']] = history
        result.append(history)
    return result


def record_node(nmo: Nmo, game: Path, work: Path, row: dict, history: list[str]) -> dict:
    with closing(Sim.start(nmo, game, int(row['level']), work, int(row['sector']))) as sim:
        for command in history:
            sim.run(command)
        sim.send('ivp-state 1')
        snapshot = sim.receive_snapshot()
    header, bodies = observation(snapshot)
    recorded = {key: row[key] for key in NODE_FIELDS if key in row}
    recorded.update(
        frame=header[0], bodies=len(bodies), state_sha256=observation_digest(snapshot)
    )
    return recorded


def write_archive(path: Path, files: dict[str, bytes]) -> None:
    """Write a ZIP whose bytes depend only on its contents."""
    with ZipFile(path, 'w') as archive:
        for name, data in files.items():
            info = ZipInfo(name)
            info.compress_type = ZIP_DEFLATED
            info.external_attr = 0o644 << 16
            archive.writestr(info, data, compresslevel=9)


def short_trace(trace: bytes, frames: int) -> bytes:
    """The first frames + 1 observations of a sparse trace, frame zero included."""
    source = io.BytesIO(trace)
    for _ in range(frames + 1):
        if len(source.read(HEADER.size)) != HEADER.size:
            raise ValueError('the full trace is shorter than the short one')
        while source.read(INDEX.size) != END_OF_FRAME:
            source.seek(BODY.size, io.SEEK_CUR)
    return trace[: source.tell()]


def record(
    nmo: Nmo,
    game: Path,
    evidence: Path,
    output: Path,
    revisions: dict[str, str],
    *,
    workers: int = 6,
    report: Callable[[str], None] = print,
) -> dict:
    """Write manifest.json, nodes.csv, short.zip and the full evidence archive into output."""
    manifest = json.loads((FIXTURES / 'manifest.json').read_text())
    routes = manifest['routes']
    with ZipFile(evidence) as archive:
        tapes = {route: archive.read(f'{route}/input-keys.bin') for route in routes}
    for route, tape in tapes.items():
        if hashlib.sha256(tape).hexdigest() != routes[route]['keys_sha256']:
            raise ValueError(f'{route}: the key tape differs from the manifest')
    with ZipFile(FIXTURES / 'short.zip') as archive:
        short = archive.read('level-1/input-keys.bin')
    if tapes['level-1'][: len(short)] != short:
        raise ValueError('the short tape is not a prefix of the Level 1 tape')
    with (FIXTURES / 'nodes.csv').open(encoding='utf-8', newline='') as source:
        nodes = list(csv.DictReader(source))

    def in_fresh_folder(function, *args):
        with TemporaryDirectory() as folder:
            return function(nmo, game, Path(folder), *args)

    output.mkdir(parents=True, exist_ok=True)
    with ThreadPoolExecutor(workers) as pool:
        traces = dict(
            zip(
                tapes,
                pool.map(lambda route: in_fresh_folder(record_route, route, tapes[route]), tapes),
            )
        )
        report(f'{len(traces)} routes recorded')
        recorded = list(
            pool.map(
                lambda item: in_fresh_folder(record_node, *item),
                zip(nodes, command_histories(nodes)),
            )
        )
        report(f'{len(recorded)} nodes recorded')

    with (output / 'nodes.csv').open('w', encoding='utf-8', newline='') as sink:
        writer = csv.DictWriter(sink, fieldnames=NODE_FIELDS, lineterminator='\n')
        writer.writeheader()
        writer.writerows(recorded)
    full = {}
    for route, trace in traces.items():
        full[f'{route}/input-keys.bin'] = tapes[route]
        full[f'{route}/A/frames.bin'] = bytes(trace.data)
        routes[route]['trace_sha256'] = trace.digest.hexdigest()
    write_archive(output / 'pre-M1-evidence.zip', full)
    write_archive(
        output / 'short.zip',
        {
            'level-1/input-keys.bin': short,
            'level-1/A/frames.bin': short_trace(full['level-1/A/frames.bin'], len(short)),
        },
    )
    for name in ('short.zip', 'nodes.csv', 'pre-M1-evidence.zip'):
        manifest['sha256'][name] = hashlib.sha256((output / name).read_bytes()).hexdigest()
    manifest['build'].update(libnmo_base=revisions['libnmo'], libivp=revisions['libivp'])
    manifest['node_observations'].update(
        libnmo_base=revisions['libnmo'], libivp_base=revisions['libivp']
    )
    (output / 'manifest.json').write_text(json.dumps(manifest, indent=2) + '\n')
    return manifest
