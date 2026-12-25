#!/usr/bin/env python3
"""Sweep one width parameter at a time using the paper PC driver."""
import argparse
import csv
import hashlib
from pathlib import Path
import subprocess
from tempfile import TemporaryDirectory

from compress_measure.review import run as pc


HERE = Path(__file__).resolve().parent
SWEEPS = {
    'FDEC_DECOPT_WIDTH_STEP': ((1, 2, 4, 8), 4, ('avx2',)),
    'FDEC_WIDTH_SHRINK_LENGTH': (range(1, 33), 8, ('fdec',)),
    'FDEC_WIDTH_SHRINK_JUMP': (range(1, 65), 8, ('fdec',)),
}


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('inputs', type=Path)
    parser.add_argument('output', type=Path)
    args = parser.parse_args()
    with (args.inputs / 'manifest.csv').open() as f:
        files = list(csv.DictReader(f))
    with (HERE.parent / '../results/pc/files.csv').open() as f:
        reference = {(r['method'], r['dataset']): r for r in csv.DictReader(f)}
    if len(files) != 23 or len({r['dataset'] for r in files}) != 23:
        parser.error('expected all 23 paper files')
    for row in files:
        digest = hashlib.sha256((args.inputs / row['file']).read_bytes()).hexdigest()
        if digest != row['filtered_sha256'] or row['main_table_values'] != reference['fdec', row['dataset']]['n']:
            parser.error(f"unexpected input: {row['dataset']}")

    args.output.mkdir(parents=True, exist_ok=True)
    with TemporaryDirectory() as work, (args.output / 'widths.csv').open('w') as results:
        tmp = Path(work)
        per_file = csv.writer(results, lineterminator='\n')
        keys = ['parameter', 'value', 'method', 'dataset']
        per_file.writerow(keys + ['n', 'bytes', 'decode'])
        for macro, (values, default, methods) in SWEEPS.items():
            for value in values:
                flags = [f'-D{macro}={value}']
                builds = [(m, pc.build(tmp, m, 'O3', defines=flags),
                           pc.build(tmp, m, 'O3', True, flags)) for m in methods]
                for i, row in enumerate(files):
                    name = row['dataset']
                    digest = None
                    for method, encoder, decoder in (builds if i % 2 == 0 else builds[::-1]):
                        data, stats = pc.measure(tmp, encoder, decoder, args.inputs / row['file'],
                                                 int(row['main_table_values']))
                        if digest is not None and digest != stats[-1]:
                            raise ValueError(f'DO streams differ: {name}, step {value}')
                        digest = stats[-1]
                        if value == default and digest != reference[method, name]['sha256']:
                            raise ValueError(f'default stream differs: {name} {macro} {method}')
                        key = [macro, value, method, name]
                        per_file.writerow(key + [stats[0], stats[1], stats[4] if method == 'avx2' else ''])
                print(f'{macro}={value}: {len(files)} files verified', flush=True)


if __name__ == '__main__':
    main()
