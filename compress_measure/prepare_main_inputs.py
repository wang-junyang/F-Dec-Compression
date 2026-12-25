"""Build and authenticate the paper's 23 inputs from user-supplied CSV files."""
import argparse
import csv
import hashlib
from pathlib import Path
from struct import iter_unpack, pack

ROOT = Path(__file__).resolve().parents[1]


def without_nan(data):
    if len(data) % 8:
        raise ValueError('partial binary64 value')
    return b''.join(data[i:i+8] for i, (bits,) in zip(range(0, len(data), 8), iter_unpack('<Q', data))
                    if bits & 0x7fffffffffffffff <= 0x7ff0000000000000)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('source', type=Path)
    args = parser.parse_args()
    manifest = ROOT / 'results/input/inputs.csv'
    output = ROOT / 'build/input'
    headers = ROOT / 'build/headers'
    headers.mkdir(parents=True, exist_ok=True)
    with (ROOT / 'results/board/codec_by_dataset.csv').open() as f:
        lengths = {r['dataset'].lower(): int(r['values']) for r in csv.DictReader(f)
                   if r['algorithm'] == 'binary64' and r['medium'] == 'nor'}
    with manifest.open() as f:
        rows = list(csv.DictReader(f))
    for row in rows:
        name, rel = row['dataset'], Path(row['file'])
        col = {'Multi-motion': 'a_x', 'Pulse-transit': 'Actuator_pos_X'}.get(name)
        source = args.source / (rel.name.replace('.f64.bin', '.csv') if col else 'Elf/'+name+'.csv')
        with source.open(encoding='utf-8-sig') as f:
            reader = csv.reader(f)
            pos = next(reader).index(col) if col else 0
            raw = b''.join(pack('<d', float((r[pos] if r else '') or 'nan')) for r in reader)
        clean = without_nan(raw)
        if len(raw) != int(row['original_values'])*8 or hashlib.sha256(clean).hexdigest() != row['filtered_sha256']:
            raise ValueError(f'{source}: input differs from paper')
        file = output / rel
        file.parent.mkdir(parents=True, exist_ok=True)
        file.write_bytes(clean)
        n = lengths[name.lower()]
        if raw[:8*n] != clean[:8*n]:
            raise ValueError(f'{name}: unexpected NaN in board prefix')
        symbol = name.replace('-', '_') + '_data'
        with (headers / (symbol+'.h')).open('w') as h:
            print(f'#include <math.h>\n#define DATASET_LEN {n}\nstatic const double {symbol}[] = {{', file=h)
            for (x,) in iter_unpack('<d', raw[:8*n]):
                print(f'    {x!r},', file=h)
            print('};', file=h)
    (output/'manifest.csv').write_bytes(manifest.read_bytes())
    print('Verified', len(rows), 'series;', sum(lengths.values()), 'board values')


if __name__ == '__main__':
    main()
