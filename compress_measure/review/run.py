"""Paired PC audit. Pass a directory prepared by prepare_main_inputs.py."""
import argparse
import csv
import hashlib
from pathlib import Path
from statistics import mean
import subprocess
from tempfile import TemporaryDirectory

HERE = Path(__file__).resolve().parent
SOURCE = HERE.parents[1] / 'compress'
METHODS = ['chimp', 'elf', 'selfstar', 'dexor', 'fdec', 'scalar', 'avx2']


def build(tmp, method, opt, decoder=False, defines=()):
    codec = {'pde': 'fdec', 'ryu': 'fdec', 'scalar': 'fdec_decopt', 'avx2': 'fdec_decopt'}.get(method, method)
    stem = ('fdec' if codec == 'fdec_decopt' else codec) + '/' + codec
    flags = ['-std=gnu11', '-' + opt, '-ffp-contract=off', *defines]
    flags += ['-ftree-vectorize', '-mavx2'] if decoder else ['-fno-tree-vectorize', '-mno-avx', '-mno-avx2']
    extra = []
    if method in ('pde', 'ryu'):
        flags.append('-D' + method.upper())
        if method == 'ryu':
            extra.append(SOURCE / 'fdec/ryu_adapter.c')
    elif codec.startswith('fdec'):
        flags.append('-DFDEC_FASTPOW')
    if codec == 'fdec_decopt':
        flags.append(f'-DDO_LAYOUT={int(method == "avx2")}')
    else:
        flags.extend([f'-DCODEC_HEADER="{stem}.h"', f'-DENCODE={codec}_compress',
                      f'-DDECODE={codec}_decompress'])
    exe = tmp / (method + opt + ('-read' if decoder else '-write'))
    subprocess.run(['gcc', *flags, '-iquote', SOURCE, HERE / 'pc.c', SOURCE / (stem+'.c'),
                    SOURCE / 'utils.c', *extra, '-lm', '-o', exe], check=True)
    return exe


def measure(tmp, exe, reader, path, n):
    """Pair encoding and decoding times only after checking both streams."""
    stream, other = tmp / 'stream', tmp / 'read-stream'
    text = subprocess.check_output([exe, path, str(n), stream], text=True)
    data = [list(map(int, line.split(','))) for line in text.splitlines()]
    if [r[0] for r in data] != list(range(10)) or len({r[1] for r in data}) != 1:
        raise ValueError(f'inconsistent rounds: {path}')
    text = subprocess.check_output([reader, path, str(n), other], text=True)
    content = stream.read_bytes()
    if len(content) != data[0][1] or content != other.read_bytes():
        raise ValueError(f'builds produced different bytes: {path} {exe}')
    for row, line in zip(data, text.splitlines(), strict=True):
        rep, size, _, dec, zeros = map(int, line.split(','))
        if (row[0], row[1], row[4]) != (rep, size, zeros):
            raise ValueError(f'round mismatch: {path} {exe}')
        row[3] = dec
    times = [[r[k]/n for r in data] for k in (2, 3)]
    size = len(content)
    summary = [n, size, n*8/size, *map(mean, times), hashlib.sha256(content).hexdigest()]
    return data, summary


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('inputs', type=Path)
    parser.add_argument('output', type=Path)
    parser.add_argument('--conversion', action='store_true', help='time the three extractors in separate runs')
    args = parser.parse_args()
    methods = ['fdec', 'pde', 'ryu'] if args.conversion else METHODS
    opt = 'O3'
    prefix = 'conversion-' if args.conversion else ''
    with (args.inputs / 'manifest.csv').open() as f:
        files = list(csv.DictReader(f))
    args.output.mkdir(parents=True, exist_ok=True)
    with TemporaryDirectory() as work, (args.output / (prefix + 'files.csv')).open('w') as per_file:
        tmp = Path(work)
        results = csv.writer(per_file, lineterminator='\n')
        results.writerow(['opt','method','dataset','n','bytes','ratio','encode','decode','sha256'])
        builds = [(m, build(tmp, m, opt), build(tmp, m, opt, True)) for m in methods]
        for i, file in enumerate(files):
            n = int(file['main_table_values'])
            name = file['dataset']
            hashes = {}
            shift = i % len(builds)
            order = builds[shift:] + builds[:shift]
            for method, exe, reader in (order[::-1] if i % 2 else order):
                data, summary = measure(tmp, exe, reader, args.inputs / file['file'], n)
                digest = summary[-1]
                key = 'scalar' if method == 'avx2' else method
                if hashes.setdefault(key, digest) != digest:
                    raise ValueError(f'output differs for {name} {method} {opt}')
                results.writerow([opt, method, name, *summary])
            print(name, flush=True)


if __name__ == '__main__':
    main()
