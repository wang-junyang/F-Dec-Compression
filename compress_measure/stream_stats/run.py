#!/usr/bin/env python3
import argparse
import ctypes as C
import hashlib
import json
import math
import pathlib
import struct
import sys

ROOT = pathlib.Path(__file__).resolve().parents[2]
from support import Codec

SCALARS = ('converted_values compact_candidates_held highprecision_entries '
           'reversion_eligible reversion_blocked_limit reversion_attempts reversions reversion_rejected '
           'raw_gamma_runs effective_gamma_runs run_length_total run_length_max required_width_sum packed_width_sum').split()
ARRAYS = [('digits', 24, 0), ('raw_gamma', 1024, -512), ('effective_gamma', 1024, -512)]
ARRAYS += [(s, 65, 0) for s in ['required_width', 'packed_width', 'normal_required_width', 'normal_packed_width',
                               'high_required_width', 'high_packed_width', 'normal_integer_width', 'high_integer_width']]
ARRAYS += [('slot_lengths', 256, 0), ('logical_run_log2', 32, 0), ('raw_run_log2', 32, 0)]
ARRAYS += [(s,1024,-512) for s in ['compact_gamma','normal_gamma','high_gamma']]


class Profile(C.Structure):
    _fields_ = [(s, C.c_size_t) for s in SCALARS] + [(s, C.c_size_t*n) for s,n,_ in ARRAYS]


def get_profile(codec):
    codec.lib.fdec_profile_get.restype = C.POINTER(Profile)
    p = codec.lib.fdec_profile_get().contents
    result = {k: getattr(p, k) for k in SCALARS}
    for k,n,offset in ARRAYS:
        result[k] = {str(i+offset): v for i,v in enumerate(getattr(p,k)) if v}
    return result


BIT_FIELDS = ['bits_first_value', 'bits_gamma_run_slots', 'bits_gamma_small_change', 'bits_gamma_large_change',
              'bits_integer_prefix', 'bits_integer_width_fields', 'bits_integer_payload', 'bits_nan', 'bits_pos_inf', 'bits_neg_inf',
              'bits_stream_header', 'bits_gamma_padding']


def check(n, bits, stats, profile):
    assert sum(stats.get(k, 0) for k in BIT_FIELDS) == bits
    assert stats['compressed_size_bits'] == bits
    assert stats['num_elems'] == n
    assert sum(stats[k] for k in ['num_normal_values', 'num_highprecision_values', 'num_special_values']) == n-1
    assert stats['bits_normal_integer'] + stats['bits_highprecision_integer'] == sum(stats[k] for k in ['bits_integer_prefix','bits_integer_width_fields','bits_integer_payload'])
    assert stats['bits_integer_payload'] == profile['packed_width_sum']
    assert stats['num_gamma_reversions'] == profile['reversions']
    assert stats['num_gamma_reversion_attempts'] == profile['reversion_attempts']
    assert sum(profile['effective_gamma'].values()) == profile['run_length_total'] == n
    assert sum(int(k)*v for k,v in profile['slot_lengths'].items()) == n
    assert 8*sum(profile['slot_lengths'].values()) == stats['bits_gamma_run_slots']
    assert profile['effective_gamma_runs']-1 == stats['bits_gamma_small_change']//4 + stats['bits_gamma_large_change']//11
    assert sum(profile['required_width'].values()) == n-1-stats['num_special_values']
    assert sum(int(k)*v for k,v in profile['packed_width'].items()) == profile['packed_width_sum']
    assert profile['required_width_sum'] <= profile['packed_width_sum']
    assert sum(profile['normal_gamma'].values()) == stats['num_normal_values']
    assert sum(profile['high_gamma'].values()) == stats['num_highprecision_values']
