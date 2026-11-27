"""Replay parameter graphs and their ordered writes against historical CK2 captures.

The .rows files record CK2 0x13022002 under Wine. Each C row identifies a
copy and the changes in parameter storage. The host-math build uses native
expectations at arithmetic results and checks each subsequent copy exactly.
"""
import argparse
import math
import os
from pathlib import Path
import struct
import subprocess

FIXTURES = Path(__file__).resolve().parents[1] / 'fixtures' / 'scalar-reads'
GROUPS = {
    'division': [('DIVISION', 'int'), ('DIVISION', 'float'), ('DIVISION', 'mixed'),
                 ('ARC_TANGENT_2', 'float')],
    'mixed': [('ADDITION', 'mixed'), ('MULTIPLICATION', 'mixed')],
    'random': [('RANDOM', 'int'), ('RANDOM', 'float')],
    'sampling': [(op, layout) for op in ('ADDITION', 'SUBTRACTION', 'MULTIPLICATION')
                 for layout in ('int', 'float')] + [(op, 'int') for op in ('AND', 'OR', 'XOR', 'MODULO')],
    'subtraction': [('SUBTRACTION', 'mixed')],
    'unary': [(tag, 'int') for tag in ('sqrtFF', 'asinFF', 'acosFF', 'inverseFI', 'inverseIF', 'oppositeBB',
                                       'oppositeFF', 'absFF', 'convertIF', 'sinFF', 'cosFF', 'tanFF',
                                       'degToRadFF', 'radToDegFF', 'perSecondFF', 'perSecondVectorComponent')],
}


UNARY = {family for family, _ in GROUPS['unary']}


def stimuli(family, layout):
    if (family, layout) == ('ARC_TANGENT_2', 'float'):
        # Inputs are in declaration order (y, x). Unequal finite magnitudes
        # distinguish the axes. Both signs matter even on zero and infinity.
        axes = [0, 0x80000000, 0x7f800000, 0xff800000]
        pairs = [(y, x) for y in axes + [0x40400000, 0xc0400000]
                 for x in axes + [0x40000000, 0xc0000000]]
        nans = [sign | kind | payload for sign in (0, 0x80000000)
                for kind in (0x7f800000, 0x7fc00000) for payload in (0x1234, 0x5678)]
        pairs += [(y, x) for y in nans for x in nans]
        pairs += [(y, x) for n in (0xff801234, 0x7fc05678) for v in (0, 0xff800000, 0x40000000)
                  for y, x in ((n, v), (v, n))]
        # Finite angles on either side of a binary32 midpoint. Include x87
        # register/store double rounding and a measured FPATAN approximation.
        pairs += [(0x49867c20, 0x4addbdc6), (0x4af0c9c2, 0x4b5df0a3),
                  (0x4afcfc0e, 0x4b7927d3), (0x4b7443af, 0xca414938)]
        # The same slope with subnormal, ordinary, and large coordinates.
        for y, x in ((0x005fbe61, 0x804dcc3f), (0x4abf7cc2, 0xca9b987e),
                     (0x7ebf7cc2, 0xfe9b987e)):
            pairs += [(y, x), (y ^ 0x80000000, x), (y, x ^ 0x80000000)]
        return pairs + [(0x3f07521b, 0x3eccbcae), (1, 0x7f7fffff), (0x80000001, 0x7f7fffff),
                        (0x7f7fffff, 1), (1, 1), (0x80000001, 0x80000001)]
    if (family, layout) == ('DIVISION', 'float'):
        # Vary sign, quiet bit and payload independently on both sides of FDIV.
        nans = [sign | kind | payload for sign in (0, 0x80000000)
                for kind in (0x7f800000, 0x7fc00000) for payload in (0x1234, 0x5678)]
        infinities = [0x7f800000, 0xff800000]
        pairs = [(a, b) for a in infinities for b in infinities]
        pairs += [(a, b) for a in nans for b in nans]
        pairs += [(a, b) for n in (0xff801234, 0x7fc05678) for other in (0x3f800000, 0xff800000)
                  for a, b in ((n, other), (other, n))]
        return pairs + [(0xff801234, 0x80000000), (0x80000000, 0), (0xbf800000, 0x80000000),
                        (0x3f800000, 0xff800000), (0xff800000, 0xc0000000),
                        (0x00c00002, 0x40400000), (0x80c00002, 0x40400000),
                        (1, 0x40000000), (0x7f7fffff, 1)]
    if family in ('perSecondFF', 'perSecondVectorComponent'):
        # (rate, scaled/clamped last delta in ms). The first four witnesses
        # separate division by 1000, a single rounding, and subnormal stores
        # at the first and second FMUL respectively.
        if family == 'perSecondFF':
            boundaries = [(0x3ffbaffe, 0x434bae6f), (0x3fcad339, 0x4218ed3f),
                          (0x3fc50205, 0x04b8bbe8), (0x01b73511, 0x4309a883)]
        else:
            boundaries = [(0x3ffd00fd, 0x401bd623), (0x3fda68f6, 0x40e49e22),
                          (0x3f90260f, 0x04a237ca), (0x0130266d, 0x43e9fd2b)]
        return boundaries + [(0x41400000, 0x41a00000), (0x41400000, 0x437a0000), (0xc1000000, 0x41a00000),
                (0x3f800000, 0), (0x3f800000, 0x80000000), (0, 0x7f800000),
                (0x7f800000, 0), (0xbf800000, 0xff800000), (1, 1),
                (0x7f7fffff, 1), (0x7f7fffff, 0x7f7fffff),
                (0x7f801234, 0xff805678), (0xffc05678, 0x7f801234),
                (0xff801234, 0x7fc01234), (0x40000000, 0xff801234)]
    if family in UNARY:
        if family == 'inverseFI':
            words = [0, 1, 0xfffffffd, 16777217, 0xfeffffff, 0x7fffffff, 0x80000000]
        elif family == 'oppositeBB':
            words = [0, 1, 0x100, 0x101, 0x80000000, 0xfffffffe]
        elif family in ('degToRadFF', 'radToDegFF'):
            # The neighbors of pi and 180 and the ordinary input 0x3fb118d5
            # distinguish the stored multipliers from double pi, reciprocal
            # division, and multiplying/dividing in two FLOAT operations.
            magnitudes = [0, 1, 0x3f800000, 0x3fb118d5, 0x4333ffff, 0x43340000, 0x43340001,
                          0x40490fda, 0x40490fdb, 0x40490fdc, 0x007fffff, 0x00800000,
                          0x7f7fffff, 0x7f800000, 0x7f801234, 0x7fc05678]
            # One-step binary32 multiplication rounds these subnormal results
            # in the opposite direction to the x87 register and FLOAT store.
            magnitudes.append(0x033b230f if family == 'degToRadFF' else 0x00017733)
            words = [sign | w for sign in (0, 0x80000000) for w in magnitudes]
        else:
            words = [0x3f000000, 0xbf000000, 0x3f800000, 0xbf800000, 0, 0x80000000,
                     0x3f200000, 0x3f7fffff, 0x3f800001, 0xbf800001, 0x7f800000,
                     0xff800000, 0x7fc01234, 0xff801234, 1, 0x80000003]
            if family == 'inverseIF':
                words += [0x2f800000, 0xaf800000, 0x2f7fffff, 0x2b000003,
                          0x20000000, 0xa0000000, 0x20000001]
            if family == 'acosFF':
                words += [0xbf7fffff, 0xbf7ffffe, 0x3f7ffffe, 0xbf800002, 0x3f800002,
                          0x3f490fdb, 0x3eaaaaab, 0x7f7fffff, 0xff7fffff, 0x7f800123, 0xffc05678,
                          0x3f7fffe9]  # acosf can round one ULP low here.
            if family in ('sinFF', 'cosFF', 'tanFF'):
                # Bracket pi/2, exercise large-angle reduction and vary NaN sign and quiet bit.
                words += [sign | w for sign in (0, 0x80000000)
                          for w in (0x3fc90fda, 0x3fc90fdb, 0x3fc90fdc,
                                    0x4f800001, 0x5effffff, 0x5f000000, 0x5f000001,
                                    0x71812345, 0x7f7fffff, 0x7f800123, 0x7fc05678)]
                # Each of these distinguishes a binary32 libm call from CK2 on the feedback graph.
                words += [0x3f21e6f7, 0x402f73d9, 0x405df227]
            if family in ('oppositeFF', 'absFF', 'convertIF'):
                words += [0x7f800123, 0xffc05678, 0x7f7fffff, 0xff7fffff,
                          0x3fc00000, 0xbfc00000, 0x4effffff, 0x4f000000, 0xcf000000,
                          0x4f000001, 0xcf000001, 0x4f800001, 0xcf800001,
                          0x5effffff, 0x5f000000, 0xdeffffff, 0xdf000000, 0xdf000001]
        return [(w, 0) for w in words]
    if layout == 'mixed' and family in ('ADDITION', 'MULTIPLICATION', 'DIVISION'):
        # Raw controls are in storage order (INT, FLOAT), including swapped calls.
        pairs = [(16777217, 0x4b800000), (16777217, 0x3f000000), (0xfeffffff, 0x3f800001),
                 (0x7fffffff, 0x40000000), (7, 0xbfc00000), (3, 0), (0, 0x80000000),
                 (16777217, 0x40400000), (0xffffffff, 0x80000000), (0, 0x7f800000),
                 (0xfffffffd, 0xff800000), (7, 0xff801234), (7, 0x7fc05678)]
        if family == 'ADDITION':
            # Low DWORD before integer addition; disambiguate both sides of a FLOAT tie.
            pairs += [(7, 0x4f800001), (0x80000000, 0xbf800000), (7, 0x5f000000),
                      (16777217, 0x2f000000), (16777217, 0xaf000000)]
        elif family == 'MULTIPLICATION':
            # The exact product is just above a FLOAT midpoint that binary64 rounds onto.
            pairs += [(0x67c14431, 0x3fbb94d1), (0x80000000, 0x4f800000),
                      (2, 0x7f7fffff), (0xffffffff, 1)]
        else:
            # Hard quotient, subnormal double rounding, both signs of zero and INT64 overflow.
            pairs += [(0x5fc17223, 0x3ff28768), (3, 0x00c00002), (3, 0x80c00002), (1, 0x7f000003),
                      (7, 0x80000000), (0, 0xbfc00000), (0xffffffff, 1), (1, 0x5f000000)]
        return pairs
    if (family, layout) in GROUPS['subtraction']:
        return [(16777217, 0x4b800000), (0xfeffffff, 0xcb800000), (16777217, 0x3f000000),
                (0x7fffffff, 0xcf000000), (7, 0xbfc00000), (0, 0x80000000),
                (16777217, 0x2f000000), (16777217, 0xaf000000), (7, 0xff801234)]
    if (family, layout) in GROUPS['sampling']:
        if layout == 'float':
            return [(0x3f800000, 0x33800000), (0x3f800001, 0x33800000), (0x80000000, 0),
                    (0x7f800000, 0xff800000), (0x7f800000, 0x7f800000), (0x80000000, 0x7f800000),
                    (0x7fc01234, 0xffc05678), (0xffc05678, 0x7fc01234),
                    (0x7f801234, 0xffc05678), (0x7fc01234, 0xff805678),
                    (0x7fc01234, 0xffc01234), (0xffc01234, 0x7fc01234),
                    (0xff805678, 0x7fc01234), (0xff805678, 0x7f801234),
                    (0x7f801234, 0xff805678), (0xff805678, 0x3f800000),
                    (0x3f800000, 0xff805678)]
        return [(7, 3), (0xfffffff9, 3), (0xfffffff9, 0xfffffffd), (7, 0), (0x7fffffff, 2)]
    return []


def probe_env(family, layout, name=''):
    env = {k: v for k, v in os.environ.items() if k not in
           ('NMO_PROBE_UNARY', 'NMO_PROBE_PAIRS', 'NMO_PROBE_SCALAR', 'NMO_PROBE_LANE')}
    env['NMO_PROBE_SCALAR'] = family
    if family in UNARY:
        env['NMO_PROBE_UNARY'] = family
    if family == 'perSecondVectorComponent':
        env['NMO_PROBE_LANE'] = name.rsplit('-', 1)[-1] if name else '0'
    pairs = stimuli(family, layout)
    if pairs:
        env['NMO_PROBE_PAIRS'] = ''.join(f'{l:08x}{r:08x}' for l, r in pairs)
    return env


def cases(group):
    for family, layout in GROUPS[group]:
        variants = [0, 2, 4, 6] if layout == 'mixed' else [0]
        if family == 'perSecondVectorComponent':
            variants = range(3)
        for variant in variants:
            # Bound producers, repeated visits, opposite declaration and stored controls.
            actions = ([variant] * 4 + [8 + variant] * 2 if layout == 'mixed'
                       else [0, 0, 2, 2, 4, 4])
            pair_action = 16 if layout == 'mixed' else 8
            raw = variant + 8 if layout == 'mixed' else 4
            # Repeat the timed read after the nested copy changes the clock.
            visits = [pair_action, raw, raw] if family in ('perSecondFF', 'perSecondVectorComponent') else [pair_action, raw]
            actions += visits * len(stimuli(family, layout))
            yield f'{family}-{layout}-{variant}', family, layout, actions


def compact(rows):
    """Lossless delta encoding. Log each copied edge even if its value is unchanged."""
    previous = []
    result = []
    for row in rows:
        parts = row.split()
        prefix = {'I': 1, 'C': 4, 'D': 3, 'S': 2, 'V': 3}[parts[0]]
        words = [int(v) for v in parts[prefix:]]
        if not words or previous and len(previous) != len(words):
            raise ValueError(f'invalid storage snapshot: {row}')
        delta = [f'{i}={w:08x}' for i, w in enumerate(words) if not previous or previous[i] != w]
        result.append(' '.join(parts[:prefix] + delta))
        previous = words
    return result


def sections(lines):
    found = {}
    for line in lines:
        if line.startswith('case '):
            name = line[5:]
            if name in found:
                raise ValueError(f'duplicate case {name}')
            found[name] = []
        else:
            found[name].append(line)
    return found


def check(label, expected, actual):
    if actual != expected:
        for i in range(max(len(actual), len(expected))):
            a, e = actual[i:i + 1], expected[i:i + 1]
            if a != e:
                raise SystemExit(f'{label} row {i + 1}\n  CK2 {e}\n  got {a}')


def real(word):
    return struct.unpack('=f', struct.pack('=I', word))[0]


def word(value):
    try:
        return struct.unpack('=I', struct.pack('=f', value))[0]
    except OverflowError:
        return 0xff800000 if value < 0 else 0x7f800000


def low_word(value):
    return int(value) & 0xffffffff if -(2**63) <= value < 2**63 else 0


TRANSCENDENTALS = {'ARC_TANGENT_2': math.atan2, 'sinFF': math.sin, 'cosFF': math.cos,
                   'tanFF': math.tan, 'acosFF': math.acos, 'asinFF': math.asin, 'sqrtFF': math.sqrt}


def native_result(family, layout, variant, left, right, clock, historical):
    """Raw controls are INT/FLOAT in storage order, independent of argument order."""
    if layout == 'mixed':
        integer = struct.unpack('=i', struct.pack('=I', left))[0]
        a, b = (integer, real(right)) if variant % 4 == 0 else (real(right), integer)
        if family == 'ADDITION' and variant < 4:
            return (integer + low_word(real(right))) & 0xffffffff
        if family == 'ADDITION':
            result = a + b
        elif family == 'SUBTRACTION':
            result = a - b
        elif family == 'MULTIPLICATION':
            result = a * b
        elif family == 'DIVISION':
            result = a / (b or 1)
        else:
            raise ValueError(f'unknown mixed operation {family}')
        rounded = word(result)
        return rounded if variant >= 4 else low_word(real(rounded))
    a, b = real(left), real(right)
    if family in TRANSCENDENTALS:
        try:
            return word(math.atan2(a, b) if family == 'ARC_TANGENT_2' else TRANSCENDENTALS[family](a))
        except ValueError:
            return word(math.nan)
    if family in ('perSecondFF', 'perSecondVectorComponent'):
        factor = 0.001 if family == 'perSecondFF' else 0.0001
        scale = real(word(real(clock) * real(word(factor))))
        return word(a * scale)
    if family in ('degToRadFF', 'radToDegFF'):
        return word(a * real(0x3c8efa35 if family == 'degToRadFF' else 0x42652ee0))
    if family == 'absFF':
        return left & 0x7fffffff
    if family == 'oppositeFF':
        return left ^ 0x80000000
    if layout == 'float':
        if family == 'DIVISION':
            return word(a / (b or 1))
        if family == 'ADDITION':
            return word(a + b)
        if family == 'SUBTRACTION':
            return word(a - b)
        if family == 'MULTIPLICATION':
            return word(a * b)
    return historical


def matches(actual, expected, transcendental):
    if actual == expected:
        return True
    if math.isnan(real(expected)):
        return math.isnan(real(actual))
    # Host libm can round differently from binary64 followed by a FLOAT store.
    return (transcendental and real(expected) != 0 and math.isfinite(real(expected))
            and math.isfinite(real(actual)) and actual >> 31 == expected >> 31 and abs(actual - expected) <= 2)


def check_case(name, family, layout, recorded, rows):
    if len(rows) != len(recorded):
        raise ValueError(f'{name}: expected {len(recorded)} rows, got {len(rows)}')
    state = []
    replacements = {}
    variant = int(name.rsplit('-', 1)[1])
    first_result = 14 if layout == 'mixed' else 11
    timed = family in ('perSecondFF', 'perSecondVectorComponent')
    visit = 0
    clock = 0
    for index, (reference, row) in enumerate(zip(recorded, rows), 1):
        fields = row.split()
        size = {'I': 1, 'C': 4, 'S': 2, 'D': 3}[fields[0]]
        event = fields[:size]
        parts = reference.split()
        actual = list(map(int, fields[size:]))
        if event != parts[:size]:
            raise ValueError(f'{name} row {index}: expected event {parts[:size]}, got {event}')
        if not state:
            state = [None] * len(actual)
        if timed and size > 1 and int(event[1]) != visit:
            visit = int(event[1])
            clock = state[-1]
        for change in parts[size:]:
            i, w = change.split('=')
            state[int(i)] = int(w, 16)
            replacements.pop(int(i), None)
        if event[0] == 'C':
            src, dst = map(int, event[2:])
            if src >= first_result:
                # The first six visits use active feedback producers. Thereafter
                # each raw operation reads the pair most recently injected at 4/5.
                expected = state[src]
                raw = int(event[1]) > 6
                if raw:
                    expected = native_result(family, layout, variant, state[4], state[5], clock, expected)
                floating = (layout == 'float' or layout == 'mixed' and variant >= 4
                            or family in UNARY - {'oppositeBB', 'inverseIF', 'convertIF'})
                valid = matches(actual[src], expected, family in TRANSCENDENTALS) if floating else actual[src] == expected
                if not valid:
                    raise ValueError(f'{name} row {index}: expected result {expected:08x}, got {actual[src]:08x}')
                replacements[src] = actual[src]
            if src in replacements:
                replacements[dst] = replacements[src]
            else:
                replacements.pop(dst, None)
        wanted = [replacements.get(i, value) for i, value in enumerate(state)]
        if actual != wanted:
            raise ValueError(f'{name} row {index}: storage mismatch on {event}: {actual} != {wanted}')


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument('--probe', type=Path, required=True)
    parser.add_argument('--group', choices=GROUPS, required=True)
    parser.add_argument('--arithmetic', choices=('native', 'emulated'), required=True)
    args = parser.parse_args()
    records = sections((FIXTURES / (args.group + '.rows')).read_text().splitlines())
    suite = list(cases(args.group))
    if records.keys() != {name for name, _, _, _ in suite}:
        raise ValueError(f'incomplete historical case list: {args.group}')
    for name, family, layout, actions in suite:
        graph = FIXTURES / f'{family}-{layout}.nmo'
        rows = subprocess.check_output([args.probe, f'--{layout}-minmax', graph, *map(str, actions)],
                                       env=probe_env(family, layout, name), text=True).splitlines()
        if args.arithmetic == 'emulated' or family == 'RANDOM' or (layout == 'int' and family not in UNARY):
            check(name, records[name], compact(rows))
        else:
            check_case(name, family, layout, records[name], rows)
    print(f'{len(suite)} graph replays, {sum(map(len, records.values()))} historical rows checked')


if __name__ == '__main__':
    main()
