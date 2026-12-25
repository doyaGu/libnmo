#!/usr/bin/env python3
"""Record the checkpoint reference data again after an intended physics change."""

import argparse
import re
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
from ballance.core.nmo import Nmo, add_nmo_argument
from ballance.verify.checkpoint_record import record


def revision(text):
    if not re.fullmatch('[0-9a-f]{40}', text):
        raise argparse.ArgumentTypeError('give the full 40-digit commit')
    return text


def main():
    parser = argparse.ArgumentParser(
        description=__doc__,
        epilog='Use the native Release build described in manifest.json. Existing fixtures are '
        'only read: review the output, then copy manifest.json, nodes.csv and short.zip.',
    )
    add_nmo_argument(parser)
    parser.add_argument('--game', type=Path, required=True)
    parser.add_argument(
        '--evidence', type=Path, required=True, help='archive that holds the key tapes'
    )
    parser.add_argument('--output', type=Path, required=True, help='new or empty folder')
    parser.add_argument('--libnmo-revision', type=revision, required=True)
    parser.add_argument('--libivp-revision', type=revision, required=True)
    parser.add_argument('--workers', type=int, default=6)
    args = parser.parse_args()
    if args.workers < 1:
        parser.error('--workers must be positive')
    if args.output.exists() and any(args.output.iterdir()):
        parser.error('--output must be empty')
    record(
        Nmo(args.nmo),
        args.game.resolve(),
        args.evidence,
        args.output,
        dict(libnmo=args.libnmo_revision, libivp=args.libivp_revision),
        workers=args.workers,
        report=lambda line: print(line, file=sys.stderr, flush=True),
    )


if __name__ == '__main__':
    main()
