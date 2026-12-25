"""Compare deterministic measurements; times and compiler-dependent sizes may vary."""
import csv
import json
from pathlib import Path
import re


def load(file, key, fields):
    with file.open() as f:
        data = list(csv.DictReader(f))
    result = {tuple(r[k] for k in key):tuple(r[k] for k in fields) for r in data}
    if not result or len(result) != len(data):
        raise ValueError(file)
    return result


for fn in ['pc/files.csv', 'pc/conversion-files.csv', 'analysis/widths.csv']:
    keys = ['method','dataset']
    fields = ['n','bytes']
    if 'widths' in fn:
        keys += ['parameter','value']
    else:
        fields += ['sha256']
    ref, got = [load(Path(d)/fn, keys, fields) for d in ['results','build']]
    if got != ref:
        raise ValueError(f'{fn}: mismatch in values, sizes or streams')
    print(fn, len(ref), 'matched')
for fn in ['pairs.csv','reuse.csv','paper-results.json','converter-audit.json']:
    ref, got = [(Path(d)/'analysis'/fn).read_text() for d in ['results','build']]
    if not (json.loads(ref) == json.loads(got) if fn.endswith('json') else ref == got):
        raise ValueError(fn)
    print(fn, 'matched')
lines = [(Path('build/recovery')/n).read_text().splitlines()[-1] for n in ('fdec.log','do.log')]
with open('results/analysis/recovery.csv') as f:
    if re.findall(r'\d+', ' '.join(lines)) != [r['interruptions'] for r in csv.DictReader(f)]:
        raise ValueError('recovery cut counts')
if Path('build/rodata.csv').read_bytes() != Path('results/analysis/rodata.csv').read_bytes():
    print('Compiler-dependent .rodata differs; see build/rodata.csv')
print('All deterministic checks passed.')
