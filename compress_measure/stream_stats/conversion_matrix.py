#!/usr/bin/env python3
"""Compare conversions on identical samples and reconcile trace costs with the bitstream."""
import argparse
import ctypes as C
import hashlib
import json
import pathlib

import numpy as np

from run import BIT_FIELDS, check, get_profile
from support import Codec

NORMAL, HIGH, SPECIAL, FIRST = range(4)


class Point(C.Structure):
    _fields_ = [(s, C.c_int64) for s in ('raw_integer', 'encoded_integer')]
    _fields_ += [(s, C.c_int16) for s in ('raw_gamma', 'encoded_gamma', 'digits')]
    _fields_ += [(s, C.c_uint8) for s in ('kind', 'required', 'packed', 'width_changed')]


def encode_trace(codec, raw):
    points = (Point * (len(raw) // 8))()
    hook = codec.lib.fdec_profile_set_trace
    hook.argtypes = [C.POINTER(Point), C.c_size_t]
    hook.restype = None
    hook(points, len(points))
    try:
        result = codec.encode(raw)
    finally:
        hook(None, 0)
    dtype = np.dtype({'names': [name for name, _ in Point._fields_],
                      'formats': ['i8', 'i8', 'i2', 'i2', 'i2', 'u1', 'u1', 'u1', 'u1'],
                      'offsets': [getattr(Point, name).offset for name, _ in Point._fields_],
                      'itemsize': C.sizeof(Point)})
    return result, np.frombuffer(points, dtype=dtype)


def n(mask):
    return int(np.count_nonzero(mask))


def total(values, mask):
    return int(values[mask].sum(dtype=np.int64))


def width_histogram(integers):
    # bit_length runs on exact Python integers, not a floating-point logarithm.
    counts = {}
    for value in integers.tolist():
        k = abs(value).bit_length()
        counts[k] = counts.get(k, 0) + 1
    return counts


def width_sum(histogram):
    return sum(int(width) * count for width, count in histogram.items())


def is_compact(t):
    return (t['kind'] < SPECIAL) & (t['digits'] <= 15)


def integer_bits(t):
    # Special markers and the raw first value are accounted separately.
    return 2 * (t['kind'] < SPECIAL) + 6 * t['width_changed'] + t['packed']


def changed_gamma(t):
    result = np.zeros(len(t), dtype=bool)
    result[1:] = t['encoded_gamma'][1:] != t['encoded_gamma'][:-1]
    return result


def trace_summary(t, stats, profile):
    compact = is_compact(t)
    assert n(t['kind'] == FIRST) == 1 and t['kind'][0] == FIRST
    for kind, name in [(NORMAL, 'normal'), (HIGH, 'highprecision'), (SPECIAL, 'special')]:
        mask = t['kind'] == kind
        assert n(mask) == stats[f'num_{name}_values']
        if kind != SPECIAL:
            assert total(integer_bits(t), mask) == stats[f'bits_{name}_integer']
    assert 6 * int(t['width_changed'].sum()) == stats['bits_integer_width_fields']
    assert int(t['packed'].sum()) == stats['bits_integer_payload']
    assert int(t['required'].sum()) == profile['required_width_sum']
    assert n(compact) == sum(profile['compact_gamma'].values())
    assert n(compact & (t['kind'] == HIGH)) == profile['compact_candidates_held']
    changed = changed_gamma(t)
    assert n(changed) + 1 == profile['effective_gamma_runs']
    return {'compact_count': n(compact),
            'compact_raw_width': width_histogram(t['raw_integer'][compact]),
            'raw_to_encoded_gamma_changes': n((t['kind'] == NORMAL) & (t['raw_gamma'] != t['encoded_gamma'])),
            'normal_encoded_gamma_changes': n((t['kind'] == NORMAL) & changed)}
