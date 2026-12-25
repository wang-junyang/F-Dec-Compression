"""Measure the effect of the run-extension limit on the paper inputs."""
import argparse
import csv
import hashlib
from pathlib import Path
import subprocess
import sys
from tempfile import TemporaryDirectory

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / 'compress_measure/stream_stats'))
from support import Codec


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('inputs', type=Path)
    parser.add_argument('results', type=Path, help='analysis directory next to pc/')
    args = parser.parse_args()
    with (args.inputs / 'manifest.csv').open() as f:
        files = list(csv.DictReader(f))
    with (args.results.parent / 'pc/files.csv').open() as f:
        digests = {r['dataset']: r['sha256'] for r in csv.DictReader(f)
                   if r['opt'] == 'O3' and r['method'] == 'fdec'}
    src = ROOT / 'compress'
    with TemporaryDirectory() as tmp, (args.results / 'reuse.csv').open('w') as f:
        out = csv.writer(f, lineterminator='\n')
        out.writerow(['limit','dataset','n','bytes','runs','reused','exponent_bits','payload_bits','width_bits','other_bits'])
        # A uint8_t streak is always below 256, so the limit never binds.
        for limit in [0, 1, 2, 4, 8, 16, 32, 64, 256]:
            lib = Path(tmp) / f'r{limit}.so'
            subprocess.run(['gcc', '-Os', '-fPIC', '-shared', '-ffp-contract=off', '-fno-tree-vectorize',
                            '-DDEBUG', '-DFDEC_FASTPOW', f'-DGAMMA_DEVIATION_LEN={limit}', '-iquote', src,
                            src/'fdec/fdec.c', src/'utils.c', '-lm', '-o', lib], check=True)
            codec = Codec(lib)
            for row in files:
                n = int(row['main_table_values'])
                raw = (args.inputs / row['file']).read_bytes()[:8*n]
                bits, stream, s = codec.encode(raw)
                decoded = codec.decode(n)
                if decoded != raw:
                    import struct
                    if any(a != b for a, b in zip(struct.iter_unpack('<d', raw), struct.iter_unpack('<d', decoded))):
                        raise ValueError(row['dataset'])
                if limit == 4 and hashlib.sha256(stream).hexdigest() != digests[row['dataset']]:
                    raise ValueError('unexpected change with instrumentation')
                short, long = s['bits_gamma_small_change'], s['bits_gamma_large_change']
                exp = short + long + s['bits_gamma_padding'] + s['bits_gamma_run_slots']
                payload, width = s['bits_integer_payload'], s['bits_integer_width_fields']
                other = sum(s['bits_'+k] for k in ('stream_header','first_value','integer_prefix','nan','pos_inf','neg_inf'))
                assert exp + payload + width + other == bits
                out.writerow([limit, row['dataset'], n, len(stream), 1 + short//4 + long//11,
                              s['num_gamma_reversions'], exp, payload, width, other + 8*len(stream)-bits])
            del codec


if __name__ == '__main__':
    main()
