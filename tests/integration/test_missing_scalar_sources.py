"""Compare unwired stock scalar calls and nested writes with CK2 0x13022002."""
from pathlib import Path
import os
import subprocess
import sys

from test_scalar_reads import check, compact, sections


FIXTURES = Path(__file__).resolve().parents[1] / "fixtures" / "missing-scalar-sources"
BINARY = [0, 0, 1, 2, 2, 1, 0, 0]
COMPARE = [6, 7, 8, 9, 1, 1, 2, 4, 4, 2, 5, 5, 0, 3, 3, 0]
VISITS = {
    "bool-and": BINARY, "bool-or": BINARY, "bool-xor": BINARY,
    "bool-compare": COMPARE, "int-compare": COMPARE,
    "parameters": [2, 1, 2, 1, 2, 3, 2, 5],
}


def main(probe):
    expected = sections((FIXTURES / "missing.rows").read_text().splitlines())
    if expected.keys() != VISITS.keys():
        raise ValueError("incomplete missing-source captures")
    env = {k: v for k, v in os.environ.items() if not k.startswith("NMO_PROBE_")}
    for mode, visits in VISITS.items():
        graph = FIXTURES / f"kernel-{mode}.nmo"
        rows = subprocess.check_output(
            [probe, f"--{mode}", graph, *map(str, visits)], text=True, env=env
        ).splitlines()
        check(mode, expected[mode], compact(rows))


if __name__ == "__main__":
    main(sys.argv[1])
