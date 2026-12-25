"""Compare adjacent shortest decimals before any online exponent decisions."""
import argparse
import csv
import ctypes as C
from math import isfinite
from pathlib import Path
from struct import iter_unpack
import subprocess
from tempfile import TemporaryDirectory


def width(d):
    return (2*d if d >= 0 else -2*d-1).bit_length()


def analyze(lib, data):
    m, digits, gamma = C.c_int64(), C.c_int16(), C.c_int16()
    args = C.byref(m), C.byref(digits), C.byref(gamma)
    prev = None
    pairs = changes = reusable = shorter = longer = before = after = extra = 0
    for (v,) in iter_unpack('<d', data):
        if not isfinite(v) or not v:
            prev = None
            continue
        lib.ryu_extract(v, *args)
        if digits.value > 15:
            prev = None
            continue
        count, g = m.value, gamma.value
        if prev is not None:
            pairs += 1
            old, old_g = prev
            k = g - old_g
            changes += k != 0
            if 0 < k <= 15 - digits.value:
                adjusted = count * 10**k
                if lib.ryu_restore(adjusted, old_g) != v:
                    raise ValueError('rescaled decimal did not round trip')
                reusable += 1
                a, b = width(count-old), width(adjusted-old)
                shorter += b < a
                longer += b > a
                before += a
                after += b
                extra += abs(adjusted).bit_length() - abs(count).bit_length()
        prev = count, g
    return pairs, changes, reusable, shorter, longer, before, after, extra


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('inputs', type=Path)
    parser.add_argument('results', type=Path)
    args = parser.parse_args()
    src = Path(__file__).resolve().parents[2] / 'compress'
    with TemporaryDirectory() as tmp, (args.inputs/'manifest.csv').open() as f, \
            (args.results/'pairs.csv').open('w') as output:
        so = Path(tmp) / 'ryu.so'
        subprocess.run(['gcc', '-Os', '-shared', '-fPIC', '-iquote', src,
                        src/'fdec/ryu_adapter.c', '-o', so], check=True)
        lib = C.CDLL(str(so))
        lib.ryu_extract.argtypes = [C.c_double, C.POINTER(C.c_int64), C.POINTER(C.c_int16), C.POINTER(C.c_int16)]
        lib.ryu_extract.restype = None
        lib.ryu_restore.argtypes = [C.c_int64, C.c_int16]
        lib.ryu_restore.restype = C.c_double
        out = csv.writer(output, lineterminator='\n')
        out.writerow(['dataset','pairs','changes','reusable','shorter','longer','before_bits','after_bits','extra_count_bits'])
        for row in csv.DictReader(f):
            data = (args.inputs/row['file']).read_bytes()[:8*int(row['main_table_values'])]
            out.writerow([row['dataset'], *analyze(lib, data)])


if __name__ == '__main__':
    main()
