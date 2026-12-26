"""Shared sampling rules for the fixed checkpoint inventory."""

import math
import random
import statistics


def distribution(values, limit=None):
    values = sorted(values)
    result = dict(
        median=statistics.median(values),
        p95=values[math.ceil(len(values) * 0.95) - 1],
        max=values[-1],
        count=len(values),
    )
    if limit is not None:
        result['over'] = sum(value > limit for value in values)
    return result


def restore_orders(serials, rounds, level, sector):
    """Each round visits every child once. Never time a transition to itself."""
    serials = list(serials)
    if len(serials) < 2 or len(set(serials)) != len(serials):
        raise ValueError('shuffled sibling restores require two or more distinct nodes')
    rng = random.Random((level << 16) | sector)
    previous = None  # Both drivers explicitly restore the sector root before the timed rounds.
    for _ in range(rounds):
        order = serials.copy()
        rng.shuffle(order)
        if order[0] == previous:
            order[0], order[1] = order[1], order[0]
        yield order
        previous = order[-1]


def timing_misses(samples):
    """List every (metric, level, sector, serial) with samples over its limit."""
    misses = []
    for metric, level, sector, serial, values, limit in samples:
        over = [value for value in values if value > limit]
        if over:
            misses.append(
                dict(metric=metric, level=level, sector=sector, serial=serial, over_ns=over)
            )
    return misses


def confirm_misses(misses, rerun, samples):
    """Measure each sector with a timing miss once more, from a new process.

    Scheduling noise lands on a different node every time. A node that is slow
    by itself misses the same metric again, and only that fails the gate.
    """
    sectors = [rerun(*key) for key in sorted({(m['level'], m['sector']) for m in misses})]
    again = timing_misses(samples(sectors))

    def key(miss):
        return miss['metric'], miss['level'], miss['sector'], miss['serial']

    first = {key(miss) for miss in misses}
    return dict(
        sectors=sectors, misses=again, repeated=[miss for miss in again if key(miss) in first]
    )


def describe_misses(title, misses):
    lines = [f'{title}: {len(misses)}']
    for miss in misses:
        node = 'root' if miss['serial'] is None else f'node {miss["serial"]}'
        times = ', '.join(f'{value / 1000:.0f}' for value in miss['over_ns'])
        lines.append(f'  L{miss["level"]} S{miss["sector"]} {node} {miss["metric"]}: {times} us')
    return '\n'.join(lines)


def check_inventory_counts(observed, expected):
    actual = {}
    for (level, _), children in observed.items():
        roots, total = actual.get(level, (0, 0))
        actual[level] = roots + 1, total + children
    wanted = {int(level): (row['roots'], row['children']) for level, row in expected.items()}
    if actual != wanted:
        raise ValueError(f'incomplete node inventory: expected {wanted}, got {actual}')


def windows_peak_working_set(pid):
    """Read the kernel's working-set high-water mark while the worker is still alive."""
    import ctypes
    from ctypes import wintypes

    class ProcessMemoryCounters(ctypes.Structure):
        _fields_ = [
            ('cb', wintypes.DWORD),
            ('PageFaultCount', wintypes.DWORD),
            ('PeakWorkingSetSize', ctypes.c_size_t),
            ('WorkingSetSize', ctypes.c_size_t),
            ('QuotaPeakPagedPoolUsage', ctypes.c_size_t),
            ('QuotaPagedPoolUsage', ctypes.c_size_t),
            ('QuotaPeakNonPagedPoolUsage', ctypes.c_size_t),
            ('QuotaNonPagedPoolUsage', ctypes.c_size_t),
            ('PagefileUsage', ctypes.c_size_t),
            ('PeakPagefileUsage', ctypes.c_size_t),
        ]

    kernel = ctypes.WinDLL('kernel32', use_last_error=True)
    kernel.OpenProcess.argtypes = (wintypes.DWORD, wintypes.BOOL, wintypes.DWORD)
    kernel.OpenProcess.restype = wintypes.HANDLE
    kernel.CloseHandle.argtypes = (wintypes.HANDLE,)
    kernel.CloseHandle.restype = wintypes.BOOL
    kernel.K32GetProcessMemoryInfo.argtypes = (
        wintypes.HANDLE,
        ctypes.POINTER(ProcessMemoryCounters),
        wintypes.DWORD,
    )
    kernel.K32GetProcessMemoryInfo.restype = wintypes.BOOL
    query_limited_information = 0x1000
    handle = kernel.OpenProcess(query_limited_information, False, pid)
    if not handle:
        raise ctypes.WinError(ctypes.get_last_error())
    try:
        counters = ProcessMemoryCounters()
        counters.cb = ctypes.sizeof(counters)
        if not kernel.K32GetProcessMemoryInfo(handle, ctypes.byref(counters), counters.cb):
            raise ctypes.WinError(ctypes.get_last_error())
        if not counters.PeakWorkingSetSize:
            raise RuntimeError('the live worker reported an empty peak working set')
        return counters.PeakWorkingSetSize
    finally:
        kernel.CloseHandle(handle)
