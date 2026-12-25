"""Audit converter candidates on the exact inputs and streams of the paper."""
import argparse
import csv
import hashlib
import json
from pathlib import Path
from statistics import mean
from tempfile import TemporaryDirectory

import numpy as np

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[1]
MEASURE = ROOT / 'compress_measure'
from build import build, FLAGS
from conversion_matrix import HIGH, encode_trace, trace_summary, is_compact, changed_gamma
from paper import without_nan
from run import get_profile, check
from support import Codec

METHODS = {'fdec': ('FDEC_FASTPOW',), 'pde': ('PDE',), 'ryu': ('RYU',)}


def read(path):
    with path.open() as f:
        return list(csv.DictReader(f))


def width(a):
    return mean(abs(int(x)).bit_length() for x in a.tolist())


def profile(codec, raw, ref=None, clean=None):
    (bits, stream, stats), trace = encode_trace(codec, raw)
    data = get_profile(codec)
    check(len(trace), bits, stats, data)
    trace_summary(trace, stats, data)
    digest = hashlib.sha256(stream).hexdigest()
    if ref is not None:
        assert int(ref['n']) == len(trace) and int(ref['bytes']) == len(stream)
        assert digest == ref['sha256']
    else:
        assert clean.encode(raw)[:2] == (bits, stream)
        assert data['reversions'] == 0
    assert np.array_equal(np.frombuffer(raw, '<d'), np.frombuffer(codec.decode(len(trace)), '<d'))
    exponent = sum(v for k, v in stats.items() if k.startswith('bits_gamma_'))
    assert data['reversions'] + data['reversion_rejected'] == data['reversion_attempts']
    cost = dict(sha256=digest, changes=int(changed_gamma(trace).sum()),
                attempts=data['reversion_attempts'], rejected=data['reversion_rejected'],
                required=int(trace['required'].sum()), exponent=exponent,
                payload=stats['bits_integer_payload'], width=stats['bits_integer_width_fields'],
                total=len(stream) * 8)
    return trace, cost


def analyze(raw, traces):
    x = np.frombuffer(raw, '<d')
    # The first record is stored raw. Its trace has no pre-reuse candidate.
    valid = np.isfinite(x) & (x != 0)
    valid[0] = False
    r = traces['ryu']
    ref = valid & is_compact(r)
    common = ref & is_compact(traces['fdec']) & is_compact(traces['pde'])
    pairs = common[1:] & common[:-1]
    assert pairs.any()
    # Evaluate the reference pair itself, independently of PDE search and caching.
    g = r['raw_gamma']
    fractional = ref & (g >= -22) & (g < 0)
    assert fractional.any() and np.all(g[ref] >= -22)
    assert np.all(np.abs(r['raw_integer'][ref]) < 10**15)
    k = -g[fractional]
    m = r['raw_integer'][fractional]
    powers = np.array([float(f'1e{i}') for i in range(23)])
    reciprocals = np.array([float(f'1e-{i}') for i in range(23)])
    assert np.array_equal(m / powers[k], x[fractional])
    misses = m * reciprocals[k] != x[fractional]
    result = dict(n=len(x), nonzero=int(valid.sum()), reference=int(ref.sum()),
                  common=int(common.sum()), pairs=int(pairs.sum()),
                  fractional=int(fractional.sum()), reciprocal_misses=int(misses.sum()),
                  min_gamma=int(g[ref].min()), max_gamma=int(g[ref].max()))
    for method, t in traces.items():
        match = is_compact(t) & (t['raw_gamma'] == g) & (t['raw_integer'] == r['raw_integer'])
        assert np.array_equal(t['kind'], r['kind'])
        if method == 'pde':
            assert not np.any(match[fractional] & misses)
        else:
            assert match[ref].all()
        a = t['raw_integer']
        diff = a[1:][pairs] - a[:-1][pairs]
        zz = (diff << 1) ^ (diff >> 63)
        assert np.all(zz >= 0)
        result[method] = dict(matches=int(match[ref].sum()),
                              rejected_pair_mismatches=int((~match[fractional] & misses).sum()),
                              candidate_change=float((np.diff(t['raw_gamma'])[pairs] != 0).mean()),
                              count_width=width(a[common]), delta_width=width(zz),
                              high=int((t['kind'] == HIGH).sum()))
    return result


def main(source):
    if not __debug__:
        raise RuntimeError('Run without -O to keep verification enabled')
    ev = ROOT / 'results'
    inputs = read(ev / 'input/inputs.csv')
    refs = {(r['dataset'], r['method']): r for r in read(ev / 'pc/conversion-files.csv') if r['opt'] == 'O3'}
    assert len(inputs) == 23 and len(refs) == 69
    results = {}
    with TemporaryDirectory() as tmp:
        build(Path(tmp), [(0, 16), (4, 16)], METHODS, flags=[*FLAGS, '-mno-avx', '-mno-avx2'])
        libs = {m: Codec(Path(tmp) / f'{m}-r4-h16-profile.so') for m in METHODS}
        no_reuse = {r['dataset']: r for r in read(ev / 'analysis/reuse.csv') if r['limit'] == '0'}
        for row in inputs:
            data = without_nan((source / row['file']).read_bytes())
            assert hashlib.sha256(data).hexdigest() == row['filtered_sha256']
            name = row['dataset']
            raw = data[:8 * int(row['main_table_values'])]
            runs = {m: profile(libs[m], raw, refs[name, m]) for m in METHODS}
            results[name] = analyze(raw, {m: run[0] for m, run in runs.items()})
            for m in METHODS:
                results[name][m]['r4'] = runs[m][1]
        del libs, runs
        for m in METHODS:
            plain = Codec(Path(tmp) / f'{m}-r0-h16.so')
            traced = Codec(Path(tmp) / f'{m}-r0-h16-profile.so')
            for row in inputs:
                name = row['dataset']
                data = without_nan((source / row['file']).read_bytes())
                raw = data[:8 * results[name]['n']]
                trace, cost = profile(traced, raw, clean=plain)
                results[name][m]['r0'] = cost
                if m == 'fdec':
                    ref = no_reuse[name]
                    assert cost['total'] == int(ref['bytes']) * 8
                    for field in ('exponent', 'payload', 'width'):
                        assert cost[field] == int(ref[field + '_bits'])
            del plain, traced
    for r in results.values():
        for key in ('r0', 'r4'):
            assert r['fdec'][key] == r['ryu'][key]
    assert len(results) == 23 and sum(r['n'] for r in results.values()) == 1925000
    print('reciprocal rejection', mean(r['reciprocal_misses'] / r['fractional'] for r in results.values()))
    for r in results.values():
        for field in ('min_gamma','max_gamma','pairs'):
            del r[field]
        for m in METHODS:
            for field in ('candidate_change','delta_width','high'):
                del r[m][field]
            for key in ('r0','r4'):
                for field in ('attempts','rejected','required'):
                    del r[m][key][field]
    Path('build/analysis').mkdir(parents=True, exist_ok=True)
    (Path('build/analysis') / 'converter-audit.json').write_text(json.dumps(results, indent=2) + '\n')


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('source', type=Path, help='filtered input directory')
    main(parser.parse_args().source)
