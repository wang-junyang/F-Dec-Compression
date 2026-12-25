#!/usr/bin/env python3
"""Validate the collected board CSV logs and derive file-weighted paper results."""
import argparse
from collections import Counter, defaultdict
import csv
import math
from pathlib import Path
import re
from statistics import mean, median

ALGORITHMS = ('binary64', 'Chimp', 'Elf', 'SElf*', 'DeXOR-checked',
              'F-Dec', 'F-Dec-DO-scalar')
RECOVERY = ('F-Dec', 'F-Dec-DO')
MEDIA = ('ram', 'nor')
ROUNDS = (0, 1, 2)
CORE_HZ = 400_000_000


def require(condition, message):
    if not condition:
        raise ValueError(message)


def save(path, rows):
    with path.open('w', newline='') as f:
        out = csv.DictWriter(f, list(rows[0]))
        out.writeheader()
        out.writerows(rows)


def header_counts(path):
    source = path.read_text()
    count = int(re.search(r'^#define DATASET_LEN (\d+)', source, re.M)[1])
    return count, count - len(re.findall(r'\bNAN\b', source))


EXPORT_NAMES = ('binary64', 'F-Dec', 'F-Dec-DO-scalar')


def streams(rows, dataset, n):
    data = {a: bytearray() for a in EXPORT_NAMES}
    sizes = {}
    for row in rows:
        if row[0] == 'codec' and row[2] in data and row[3:5] == ['nor', '2']:
            _, ds, alg, _, _, count, size, _, _, ok = row
            require(ds == dataset and int(count) == n and ok == '1' and alg not in sizes
                    and 0 < int(size) <= 32768, row)
            sizes[alg] = int(size)
        if row[0] == 'stream':
            _, alg, offset, block = row
            require(alg in sizes and int(offset) == len(data[alg]) < sizes[alg]
                    and len(block) == 2 * min(32, sizes[alg] - int(offset))
                    and re.fullmatch('[0-9a-fA-F]+', block), (dataset, alg, offset))
            data[alg].extend(bytes.fromhex(block))
    require({a: len(b) for a, b in data.items()} == sizes and sizes['binary64'] == 8*n,
            f'{dataset}: missing or truncated exports (enable PAPER_EXPORT_STREAMS)')
    return data


def read_run(path, source_values, non_nan_values, signatures, fdec_burst=None, synced=False):
    runs, restores = [], []
    raw = path.read_bytes()
    prefix_bytes = raw.index(b'config,dwt_probe,')
    require(prefix_bytes == 0, path)
    rows = [r for r in csv.reader(raw[prefix_bytes:].decode('ascii').splitlines()) if r]
    by_tag = defaultdict(list)
    for r in rows:
        by_tag[r[0]].append(r)
    allowed = {'config', 'columns', 'dwt', 'codec', 'recovery', 'recovery_max', 'done'}
    if synced:
        allowed.add('stream')
    require(set(by_tag) <= allowed, f'{path}: unexpected rows: {set(by_tag) - allowed}')
    require(rows[-1] == ['done', 'paper_benchmark'] and len(by_tag['done']) == 1, path)
    config = {r[1]: r[2:] for r in by_tag['config']}
    expected_configs = {'dwt_probe', 'dataset', 'source_values', 'codec_commit', 'do_recovery_burst'}
    if fdec_burst is not None:
        expected_configs.add('fdec_recovery_burst')
    require(len(by_tag['config']) == len(config) and config.keys() == expected_configs
            and config['dwt_probe'][:2] == ['v2', 'build'], path)
    if fdec_burst is not None:
        require(config['fdec_recovery_burst'] == [str(fdec_burst)], path)
    require(config['codec_commit'] == ['per_value', 'dexor_rho', '8', 'dexor_skip_available', '-1', 'dexor_checked', '1'] and config['do_recovery_burst'] == ['1'], path)
    dataset, *settings = config['dataset']
    require(dataset.casefold() == path.stem.casefold() and settings == ['core_hz', str(CORE_HZ), 'nor', '1', 'base', '32505856', 'region', '32768'], path)
    require(config['source_values'] == [str(source_values), 'non_nan_values', str(non_nan_values), 'workspace_bytes', '49200'], path)
    if synced:
        streams(rows, dataset, non_nan_values)
    dwt = {r[1]: r for r in by_tag['dwt']}
    require(len(dwt) == len(by_tag['dwt']) and set(dwt) >= {'startup', 'quiet-before-uart', 'after-headers', 'binary64-ram-encode', 'binary64-ram-decode'} and set(dwt) <= {'startup', 'quiet-before-uart', 'after-headers', 'binary64-ram-encode', 'binary64-ram-decode', 'after-rearm'}, path)
    for stage in ('binary64-ram-encode', 'binary64-ram-decode'):
        r = dwt[stage]
        require(int(r[4]) == (int(r[3]) - int(r[2])) % 2**32 and 0 < int(r[4]) < CORE_HZ and all(int(v, 16) & 1 for v in r[7:9]) and all(int(v, 16) & (1 << 24) for v in r[9:11]), (path, r))
    verify = Counter()
    sizes = defaultdict(set)
    for r in by_tag['codec']:
        _, ds, alg, medium, run, vals, size, enc, dec, ok = r
        run, vals, size, enc, dec = map(int, (run, vals, size, enc, dec))
        require(ok == '1', (path, r))
        require(ds == dataset and vals == non_nan_values and 0 < size <= 32768 and all(0 < x < 2**32 for x in (enc, dec)), (path, r))
        if alg == 'binary64':
            require(size == vals * 8, (path, r))
            if medium == 'ram' and run == 0:
                require((enc, dec) == tuple(int(dwt[s][4]) for s in ('binary64-ram-encode', 'binary64-ram-decode')), (path, r))
        verify[alg, medium, run] += 1
        sizes[alg].add(size)
        runs.append(dict(dataset=dataset, algorithm=alg, medium=medium, round=run, values=vals,
                         bytes=size, encode_cycles=enc, decode_cycles=dec, ok=int(ok)))
    require(verify == Counter((a, m, r) for a in ALGORITHMS for m in MEDIA for r in ROUNDS), path)
    require(all(len(s) == 1 for s in sizes.values()), path)
    recovery_groups = defaultdict(list)
    for r in by_tag['recovery']:
        _, alg, medium, scenario, run, block, count, cycles, ok = r
        run, block, count, cycles = map(int, (run, block, count, cycles))
        require(ok == '1' and 0 <= block < 8 and 0 < count <= 2048 and 0 < cycles < 2**32, (path, r))
        recovery_groups[alg, medium, run].append((scenario, block, count, cycles))
        restores.append(dict(dataset=dataset, algorithm=alg, medium=medium, scenario=scenario,
                             round=run, block=block, values=count, cycles=cycles))
    require(set(recovery_groups) == {(a, m, r) for a in RECOVERY for m in MEDIA for r in ROUNDS}, path)
    for (a, _, _), vals in recovery_groups.items():
        signature = [v[:3] for v in vals]
        require(len(signature) == {'F-Dec': 294, 'F-Dec-DO': 187}[a], path)
        require(signature == signatures.setdefault(a, signature), path)
    verify = Counter()
    for _, a, m, cycles, ok in by_tag['recovery_max']:
        require(ok == '1' and int(cycles) == max(v[3] for r in ROUNDS for v in recovery_groups[a, m, r]), path)
        verify[a, m] += 1
    require(verify == Counter((a, m) for a in RECOVERY for m in MEDIA), path)
    check = dict(dataset=dataset, build=config['dwt_probe'][2], input_values=source_values,
                       non_nan_values=non_nan_values, leading_noise_bytes=prefix_bytes, dwt_rearmed=int('after-rearm' in dwt),
                       quiet_demcr_after=dwt['quiet-before-uart'][10], codec_rows=len(by_tag['codec']),
                       failed_codec_rows=sum(r[-1] == '0' for r in by_tag['codec']),
                       recovery_rows=len(by_tag['recovery']), recovery_max_rows=len(by_tag['recovery_max']))
    return runs, restores, check


def main():
    ap = argparse.ArgumentParser(description=__doc__)
    root = Path(__file__).resolve().parent
    repo = root.parents[3]
    ap.add_argument('--logs', type=Path, default=root / 'raw')
    ap.add_argument('--headers', type=Path, default=repo / 'board' / 'NORENV' / 'Elf' / 'c_export')
    ap.add_argument('--output', type=Path, default=root)
    ap.add_argument('--synced', action='store_true', help='Both burst readers enabled and NOR streams exported')
    args = ap.parse_args()
    if args.synced and args.output.resolve() == root:
        ap.error('Use --output with a separate directory for new measurements')
    headers = {p.stem.removesuffix('_data').replace('_', '-').casefold(): p for p in args.headers.glob('*_data.h')}
    logs = {p.stem.casefold(): p for p in args.logs.glob('*.txt')}
    require(len(list(args.logs.glob('*.txt'))) == len(logs) == len(headers) == 23 and logs.keys() == headers.keys(), 'Missing or extra dataset logs/headers')

    runs, restores, checks = [], [], []
    signatures = {}
    for k, path in sorted(logs.items()):
        run, recovery, check = read_run(path, *header_counts(headers[k]), signatures,
                                        fdec_burst=1 if args.synced else None, synced=args.synced)
        runs.extend(run)
        restores.extend(recovery)
        checks.append(check)

    grouped = defaultdict(list)
    for r in runs:
        grouped[r['dataset'], r['algorithm'], r['medium']].append(r)
    by_dataset, spread = [], []
    for (dataset, algorithm, medium), rs in grouped.items():
        vals, size = rs[0]['values'], rs[0]['bytes']
        r = dict(dataset=dataset, algorithm=algorithm, medium=medium, values=vals,
                 bytes=size, bits_per_value=8 * size / vals, ratio=8 * vals / size,
                 checked=all(v['ok'] for v in rs))
        for phase in ('encode', 'decode'):
            cycles = [v[phase + '_cycles'] for v in rs]
            c = median(cycles)
            r[phase + '_us_per_value'] = c * 1e6 / (CORE_HZ * vals)
            r[phase + '_MiB_per_s'] = 8 * vals * CORE_HZ / (c * 2**20)
            spread.append(dict(dataset=dataset, algorithm=algorithm, medium=medium, phase=phase,
                               range_over_median=(max(cycles) - min(cycles)) / c))
        by_dataset.append(r)

    summary = []
    for a in ALGORITHMS:
        for m in MEDIA:
            rs = [v for v in by_dataset if (v['algorithm'], v['medium']) == (a, m)]
            require(len(rs) == 23 and all(v['checked'] for v in rs), (a, m))
            r = dict(scope='23-files', algorithm=a, medium=m, datasets=len(rs))
            for key in ('ratio', 'bits_per_value'):
                r[key + '_mean'] = mean(v[key] for v in rs)
                r[key + '_gmean'] = math.exp(mean(math.log(v[key]) for v in rs))
            for key in ('encode_us_per_value', 'decode_us_per_value', 'encode_MiB_per_s', 'decode_MiB_per_s'):
                r[key + '_mean'] = mean(v[key] for v in rs)
            summary.append(r)

    recovery_summary = []
    for a in RECOVERY:
        for m in MEDIA:
            rs = [v for v in restores if (v['algorithm'], v['medium']) == (a, m)]
            peak = max(rs, key=lambda v: v['cycles'])
            recovery_summary.append(dict(algorithm=a, medium=m, cases=len(rs),
                                         max_us=peak['cycles'] * 1e6 / CORE_HZ, **{n: peak[n] for n in ('cycles', 'dataset', 'scenario', 'round', 'block', 'values')}))
    args.output.mkdir(parents=True, exist_ok=True)
    for name, rows in [('validation', checks), ('codec_by_dataset', by_dataset), ('codec_summary', summary),
                       ('timing_spread', spread), ('recovery_summary', recovery_summary)]:
        save(args.output / (name + '.csv'), rows)
    print(f'Validated the structure of {len(checks)} logs: {len(runs)} codec rows, '
          f'{sum(not v["ok"] for v in runs)} failing; {len(restores)} recovery rows, all passing.')


if __name__ == '__main__':
    main()
