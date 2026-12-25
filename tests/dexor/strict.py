"""Verify the strict C configuration against the pinned Java extension."""
import argparse
import csv
from pathlib import Path
from tempfile import TemporaryDirectory
import sys

from compare import (JAVA, JAVA_SOURCES, ROOT, count_differences, rows, run, same_stream)

REVISION = '28cadc2c06ac0e447eb26e1e6ae42303aed15cb6'


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('extension', type=Path)
    parser.add_argument('inputs', type=Path, help='prepare_main_inputs.py output')
    args = parser.parse_args()
    if (run('git', '-C', args.extension, 'rev-parse', 'HEAD').strip() != REVISION
            or run('git', '-C', args.extension, 'diff', 'HEAD', '--', 'src')):
        parser.error(f'expected clean Java sources at {REVISION}')
    with (args.inputs / 'manifest.csv').open() as f:
        files = list(csv.DictReader(f))
    with TemporaryDirectory() as temp:
        tmp = Path(temp)
        paths = []
        for i, row in enumerate(files):
            n = int(row['main_table_values'])
            data = (args.inputs / row['file']).read_bytes()[:8*n]
            if len(data) != 8*n:
                raise ValueError(row['file'])
            path = tmp / f'{i}.bin'
            path.write_bytes(data)
            paths.append(path)
        source = args.extension.resolve() / 'src/main/java'
        run('java', JAVA / 'Build.java', '-d', tmp, JAVA / 'Oracle.java',
            *(source / name for name in JAVA_SOURCES))
        java = rows(run('java', '-cp', tmp, 'Oracle', 'mode:strict', tmp, '1', *paths))
        c = ROOT / 'compress'
        run('gcc', '-Os', '-ffp-contract=off', '-D_GNU_SOURCE', '-DDEXOR_EXTENSION_STRICT',
            '-iquote', c, JAVA.parent / 'roundtrip.c', c / 'dexor/dexor.c', c / 'utils.c',
            '-lm', '-o', tmp / 'test')
        strict = rows(run(tmp / 'test', '1', tmp, '1', *paths))
        out = csv.writer(sys.stdout, lineterminator='\n')
        out.writerow(('dataset', 'values', 'java_bits', 'strict_bits', 'different_values', 'same_stream'))
        for i, (row, path) in enumerate(zip(files, paths)):
            jn, jb, _, status, *_ = java[path]
            cn, cb, *_ = strict[path]
            if status != '-' or cn != jn or cn != row['main_table_values']:
                raise ValueError((row['dataset'], status))
            errors = count_differences(path, tmp / f'c1-{i}.decoded')
            equal = jb == cb and same_stream(tmp / f'java-{i}.stream', tmp / f'c1-{i}.stream', int(jb))
            out.writerow((row['dataset'], jn, jb, cb, errors, int(equal)))
            if not equal or errors or count_differences(path, tmp / f'java-{i}.decoded'):
                raise ValueError(row['dataset'])


if __name__ == '__main__':
    main()
