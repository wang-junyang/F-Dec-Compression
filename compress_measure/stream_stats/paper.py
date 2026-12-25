#!/usr/bin/env python3
"""Measure reference decimal features and F-Dec reversion on the PC main-table inputs."""
import argparse
from collections import Counter
import csv
import ctypes as C
import hashlib
import json
import math
from pathlib import Path
from statistics import mean
from struct import iter_unpack
import subprocess
import sys
from tempfile import TemporaryDirectory

from build import build, ROOT, FLAGS
from run import check, get_profile
from support import Codec

sys.path.insert(0, str(ROOT / 'compress_measure'))
from prepare_main_inputs import without_nan

MAIN = ROOT / 'results/input'
PAPER_FLAGS = ['-Os' if f == '-O3' else f for f in FLAGS]


def tuples(library, raw):
    """Yield one observation per position; None breaks the chain of neighbors."""
    m, digits, gamma = C.c_int64(), C.c_int16(), C.c_int16()
    args = C.byref(m), C.byref(digits), C.byref(gamma)
    for (v,) in iter_unpack('<d', raw):
        if not math.isfinite(v) or v == 0:
            yield None
            continue
        library.ryu_extract(v, *args)
        if digits.value <= 15 and library.ryu_restore(m.value, gamma.value) != v:
            raise ValueError(f'Ryū round trip failed for {v!r}')
        yield m.value, digits.value, gamma.value


def features(points):
    digits, runs, integers, deltas, changes = (Counter() for _ in range(5))
    pairs = compact = length = 0
    prev = prev_width = None
    for point in points:
        if point is not None:
            digits[point[1]] += 1
        if point is None or point[1] > 15:
            if length:
                runs[length] += 1
            prev = prev_width = None
            length = 0
            continue
        m, _, gamma = point
        compact += 1
        if prev is not None:
            pairs += 1
        if prev is None or gamma != prev[2]:
            if length:
                runs[length] += 1
            length = 1
            prev_width = None
        else:
            length += 1
            diff = m - prev[0]
            width = (2 * diff if diff >= 0 else -2 * diff - 1).bit_length()
            integers[abs(m).bit_length()] += 1
            deltas[width] += 1
            if prev_width and width:
                changes[abs(width - prev_width)] += 1
            prev_width = width
        prev = point
    if length:
        runs[length] += 1
    assert sum(k * n for k, n in runs.items()) == compact
    assert sum(deltas.values()) == sum(integers.values()) == compact - sum(runs.values())
    return dict(finite_nonzero=sum(digits.values()), compact=compact, pairs=pairs,
                same_scale=sum(deltas.values()), nonzero_triples=sum(changes.values()),
                digits=digits, runs=runs, integer_width=integers, delta_width=deltas,
                width_change=changes)


def measure(clean, profiled, raw):
    n = len(raw) // 8
    bits, stream, _ = clean.encode(raw)
    pbits, pstream, stats = profiled.encode(raw)
    if (bits, stream) != (pbits, pstream):
        raise ValueError('profiling changed the output')
    profile = get_profile(profiled)
    check(n, bits, stats, profile)
    for codec in (clean, profiled):
        decoded = codec.decode(n)
        if decoded != raw and any(a != b for a, b in zip(iter_unpack('<d', raw), iter_unpack('<d', decoded))):
            raise ValueError('F-Dec round trip failed')
    parts = dict(exponent=sum(stats['bits_gamma_' + field] for field in
                              ('run_slots', 'padding', 'small_change', 'large_change')),
                 payload=stats['bits_integer_payload'], widths=stats['bits_integer_width_fields'],
                 other=sum(stats['bits_' + field] for field in
                           ('stream_header', 'first_value', 'integer_prefix', 'nan', 'pos_inf', 'neg_inf'))
                       + len(stream) * 8 - bits)
    assert sum(parts.values()) == len(stream) * 8
    return dict(bytes=len(stream), logical_bits=bits, final_padding=len(stream)*8-bits,
                bits=parts, runs=profile['effective_gamma_runs'], slots=stats['bits_gamma_run_slots']//8,
                attempts=stats['num_gamma_reversion_attempts'], accepted=stats['num_gamma_reversions'],
                high=stats['num_highprecision_values'], sha256=hashlib.sha256(stream).hexdigest())


def summarize(rows):
    def ratio(a, b):
        return a / b if b else None

    def average(hist):
        return ratio(sum(k * v for k, v in hist.items()), sum(hist.values()))

    def column(fn):
        values = [v for row in rows if (v := fn(row['features'])) is not None]
        return dict(files=len(values), mean=mean(values) if values else None)

    result = dict(files=len(rows), values=sum(r['n'] for r in rows),
                  compact=column(lambda f: ratio(f['compact'], f['finite_nonzero'])),
                  same_scale=column(lambda f: ratio(f['same_scale'], f['pairs'])),
                  run_length=column(lambda f: average(f['runs'])),
                  singleton_runs=column(lambda f: ratio(f['runs'].get(1, 0), sum(f['runs'].values()))),
                  integer_width=column(lambda f: average(f['integer_width'])),
                  delta_width=column(lambda f: average(f['delta_width'])),
                  change_at_most_one=column(lambda f: ratio(f['width_change'][0] + f['width_change'][1],
                                                           f['nonzero_triples'])))
    for key in ('R0', 'R4', 'PDE'):
        result[key] = dict(ratio=mean(8*r['n']/r[key]['bytes'] for r in rows),
                           bpp=mean(8*r[key]['bytes']/r['n'] for r in rows),
                           parts={k: mean(r[key]['bits'][k]/r['n'] for r in rows)
                                  for k in rows[0][key]['bits']})
    before, after = result['R0'], result['R4']
    savings = {k: before['parts'][k] - after['parts'][k] for k in before['parts']}
    assert math.isclose(sum(savings.values()), before['bpp'] - after['bpp'], abs_tol=1e-12)
    result['saved_bpp'] = savings
    return result


def run(source, work):
    if not __debug__:
        raise RuntimeError('run without -O to enable profile checks')
    build(work, [(0, 16), (4, 16)], {'fdec-fastpow': ('FDEC_FASTPOW',)}, flags=PAPER_FLAGS)
    build(work, [(4, 16)], {'pde': ('PDE',)}, flags=PAPER_FLAGS)
    ryu = work / 'ryu.so'
    subprocess.run(['gcc', *PAPER_FLAGS, '-shared', '-iquote', str(ROOT/'compress'),
                    str(ROOT/'compress/fdec/ryu_adapter.c'), '-o', str(ryu)], check=True)
    lib = C.CDLL(str(ryu))
    lib.ryu_extract.argtypes = [C.c_double, C.POINTER(C.c_int64), C.POINTER(C.c_int16), C.POINTER(C.c_int16)]
    lib.ryu_extract.restype = None
    lib.ryu_restore.argtypes = [C.c_int64, C.c_int16]
    lib.ryu_restore.restype = C.c_double
    with (MAIN.parent/'pc/files.csv').open() as f:
        reference = {r['dataset']: r for r in csv.DictReader(f)
                     if r['opt'] == 'O3' and r['method'] == 'fdec'}
    with (MAIN.parent/'pc/conversion-files.csv').open() as f:
        conversion = {(r['method'], r['dataset']): r['sha256'] for r in csv.DictReader(f)}
    with (MAIN/'inputs.csv').open() as f:
        manifest = list(csv.DictReader(f))
    rows = []
    for key, prefix in [('R0', 'fdec-fastpow-r0-h16'), ('R4', 'fdec-fastpow-r4-h16'),
                        ('PDE', 'pde-r4-h16')]:
        clean = Codec(work/(prefix+'.so'))
        profiled = Codec(work/(prefix+'-profile.so'))
        for i, entry in enumerate(manifest):
            name = entry['dataset']
            data = without_nan((source/entry['file']).read_bytes())
            if hashlib.sha256(data).hexdigest() != entry['filtered_sha256']:
                raise ValueError(f'{name}: main-table input mismatch')
            n = int(entry['main_table_values'])
            assert n == len(data)//8000*1000 and n > 0
            raw = data[:n*8]
            if key == 'R0':
                rows.append(dict(dataset=name, n=n, features=features(tuples(lib, raw))))
            result = measure(clean, profiled, raw)
            rows[i][key] = result
            if key == 'PDE':
                assert result['sha256'] == conversion['pde', name], name
            elif key == 'R4':
                assert result['sha256'] == conversion['fdec', name] == conversion['ryu', name], name
                assert result['bytes'] == int(reference[name]['bytes']), name
                assert result['sha256'] == reference[name]['sha256'], name
                assert result['high'] == rows[i]['R0']['high'], name
            else:
                assert result['attempts'] == result['accepted'] == 0
        del clean, profiled
    summary = summarize(rows)
    assert summary['files'] == 23 and summary['values'] == 1925000
    for row in rows:
        for key in ('R0', 'R4', 'PDE'):
            row[key] = {k:row[key][k] for k in ('bytes','sha256','bits')}
    return dict(summary=summary, datasets=rows)


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('source', type=Path, help='filtered input directory')
    parser.add_argument('output', type=Path, help='new JSON file for the paper figures')
    args = parser.parse_args()
    with TemporaryDirectory() as tmp:
        report = run(args.source, Path(tmp))
    with args.output.open('x') as f:
        json.dump(report, f, indent=2, sort_keys=True)
        f.write('\n')
    print(json.dumps(report['summary'], indent=2))
