#!/usr/bin/env python3
"""Decode the final NOR streams on the PC and compare with the board's binary64 bytes."""
import argparse
import csv
import math
from pathlib import Path
import re
import struct
import subprocess
import tempfile

from analyze_board import EXPORT_NAMES, header_counts, require, streams

HERE = Path(__file__).resolve().parent
REPO = HERE.parents[3]


def main():
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument('logs', type=Path, help='one .txt log or a directory of logs')
    ap.add_argument('--headers', type=Path, default=REPO / 'board/NORENV/Elf/c_export')
    args = ap.parse_args()
    headers = {p.stem.removesuffix('_data').replace('_', '-').casefold(): p
               for p in args.headers.glob('*_data.h')}
    logs = sorted(args.logs.glob('*.txt')) if args.logs.is_dir() else [args.logs]
    require(logs and len({p.stem.casefold() for p in logs}) == len(logs), 'No logs or duplicate names')
    with tempfile.TemporaryDirectory() as tmp:
        exe = Path(tmp) / 'verify'
        subprocess.run(['gcc', '-O3', '-ffp-contract=off', '-std=gnu11', '-DFDEC_FASTPOW',
                        '-iquote', 'compress', HERE / 'verify_streams.c', 'compress/fdec/fdec.c',
                        'compress/fdec/fdec_decopt.c', 'compress/utils.c', '-lm', '-o', exe],
                       cwd=REPO, check=True)
        total = 0
        for path in logs:
            rows = [r for r in csv.reader(path.read_text(encoding='ascii').splitlines()) if r]
            require(rows and rows[0][:2] == ['config', 'dwt_probe'] and rows[-1] == ['done', 'paper_benchmark']
                    and sum(r[0] == 'done' for r in rows) == 1 and not any(r[0] == 'error' for r in rows), path)
            datasets = [r[2] for r in rows if r[:2] == ['config', 'dataset']]
            require(len(datasets) == 1 and datasets[0].casefold() == path.stem.casefold(), path)
            header = headers[path.stem.casefold()]
            _, n = header_counts(header)
            data = streams(rows, datasets[0], n)
            literals = re.search(r'static const double \w+\[\]\s*=\s*\{([^}]*)\}', header.read_text())[1]
            values = [float(s) for s in literals.split(',') if s.strip()]
            expected = b''.join(struct.pack('<d', v) for v in values if not math.isnan(v))
            require(expected == data['binary64'], f'{path}: board input differs from header; check input/rounding')
            print(path.stem, end=': ', flush=True)
            subprocess.run([exe, str(n), *(str(len(data[a])) for a in EXPORT_NAMES[1:])],
                           input=b''.join(data[a] for a in EXPORT_NAMES), check=True)
            total += n
        print(f'{len(logs)} logs, {total} samples verified.')


if __name__ == '__main__':
    main()
