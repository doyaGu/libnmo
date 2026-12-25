"""The recorder must write what the verifier reads."""

import io
import json
import sys
import unittest
from pathlib import Path
from zipfile import ZipFile

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
from ballance.verify.checkpoint import BODY, FIXTURES, read_frames
from ballance.verify.checkpoint_record import TraceWriter, command_histories, short_trace


def body(entity, x):
    return BODY.pack(entity, 1, 0, 0, x, *([0.0] * 12))


class CheckpointRecordTest(unittest.TestCase):
    def test_bodies_that_move_appear_and_leave_read_back(self):
        frames = [
            ((0, 0, 7, 0, 0, 0, 2), {5: body(5, 1.0), 7: body(7, 2.0)}),
            ((1, 4, 7, 0, 0, 0, 2), {5: body(5, 1.0), 7: body(7, 2.5)}),
            ((2, 4, 7, 0, 0, 0, 3), {5: body(5, 1.0), 6: body(6, 0.0), 7: body(7, 2.5)}),
            ((3, 0, 7, 0, 1, 0, 1), {7: body(7, 2.5)}),
        ]
        trace = TraceWriter()
        for header, rows in frames:
            trace.add(header, rows)
        self.assertEqual(list(read_frames(io.BytesIO(bytes(trace.data)))), frames)
        self.assertEqual(
            list(read_frames(io.BytesIO(short_trace(bytes(trace.data), 1)))), frames[:2]
        )
        with self.assertRaisesRegex(ValueError, 'shorter'):
            short_trace(bytes(trace.data), len(frames))

    def test_the_stored_short_trace_is_encoded_the_same_way(self):
        with ZipFile(FIXTURES / 'short.zip') as archive:
            stored = archive.read('level-1/A/frames.bin')
        trace = TraceWriter()
        for header, rows in read_frames(io.BytesIO(stored)):
            trace.add(header, rows)
        self.assertEqual(bytes(trace.data), stored)

    def test_the_digest_ignores_slot_order(self):
        header = (0, 0, 5, 0, 0, 0, 2)
        rows = {5: body(5, 1.0), 7: body(7, 2.0)}
        one, other = TraceWriter(), TraceWriter()
        one.add(header, rows)
        other.add(header, dict(reversed(rows.items())))
        self.assertEqual(one.digest.digest(), other.digest.digest())

    def test_histories_follow_parents_within_a_sector(self):
        def row(sector, serial, parent, *commands):
            return dict(
                level='1',
                sector=sector,
                serial=serial,
                parent=parent,
                commands=json.dumps(commands),
            )

        rows = [row('1', '0', ''), row('1', '1', '0', 'a'), row('2', '0', '')]
        rows += [row('1', '2', '1', 'b', 'c'), row('2', '1', '0', 'd')]
        self.assertEqual(command_histories(rows), [[], ['a'], [], ['a', 'b', 'c'], ['d']])


if __name__ == '__main__':
    unittest.main()
