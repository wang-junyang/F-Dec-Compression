"""Summarize paper measurements without compiling codecs or running plots."""
import csv
import json
from pathlib import Path
from statistics import mean
import struct
import sys

root = Path(sys.argv[1] if len(sys.argv) > 1 else 'results')
archive = root == Path('results')


def rows(name):
    with (root/name).open() as f:
        return list(csv.DictReader(f))


def bits(x):
    return struct.unpack('>Q', struct.pack('>d', x))[0]


def span(x, y):
    v = bits(x) ^ bits(y)
    return v.bit_length() - (v & -v).bit_length() + 1


print('Table 1: binary64, XOR, erased XOR, suffix, Zig-zag delta (bits)')
print(64, span(23.98, 24.01), span(23.9765625, 24.0078125), (401).bit_length(), (2*(2401-2398)).bit_length())
report = json.loads((root/'analysis/paper-results.json').read_text())
s = report['summary']
pairs = rows('analysis/pairs.csv')


def total(k):
    return sum(int(r[k]) for r in pairs)


n = total('reusable')
print('Table 2: triples, similar widths, exponent changes, reusable pairs, extra bits, before, after, narrower')
print(sum(d['features']['nonzero_triples'] for d in report['datasets']), f"{s['change_at_most_one']['mean']:.2%}",
      total('changes'), n, f"({n/total('changes'):.2%})", *(f'{total(k)/n:.2f}' for k in ('extra_count_bits','before_bits','after_bits')),
      f"{total('shorter')/n:.2%}")
if archive:
    print('Table 3 (format specification): results/analysis/prefix.csv')
for title, filename in [('Table 4 and Fig. 9a', 'files'), ('Table 5', 'conversion-files')]:
    records = rows('pc/'+filename+'.csv')
    print(title, 'ratio, bits/value, encode and decode ns/value')
    for m in dict.fromkeys(r['method'] for r in records):
        data = [r for r in records if r['method']==m]
        if len(data)!=23 or sum(int(r['n']) for r in data)!=1925000:
            raise ValueError(m)
        size = mean(8*int(r['bytes'])/int(r['n']) for r in data)
        ratio, enc, dec = [mean(float(r[k]) for r in data) for k in ('ratio','encode','decode')]
        print(f'{m:12s} {ratio:7.2f} {size:7.2f} {enc:8.2f} {dec:8.2f}')
print('Table 5: standalone encoder .rodata (bytes)')
for r in rows('analysis/rodata.csv' if archive else 'rodata.csv'):
    print(r['method'],r['bytes'])
if archive:
    strict = rows('pc/dexor-footnote.csv')
    print('DeXOR strict (footnote only): %.2fx' % mean(8*int(r['values'])/((int(r['java_bits'])+7)//8) for r in strict))
print('Fig. 7: R=0 to R=4: %.2f bits/value saved' % (s['R0']['bpp']-s['R4']['bpp']))
widths = rows('analysis/widths.csv')
for param in dict.fromkeys(r['parameter'] for r in widths):
    def group(value):
        return [r for r in widths if r['parameter']==param and int(r['value'])==value]
    for_step = param.endswith('STEP')
    sizes = {}
    for v in sorted({int(r['value']) for r in widths if r['parameter']==param}):
        data = group(v)
        if len(data)!=23:
            raise ValueError((param,v))
        sizes[v] = mean(8*int(r['bytes'])/int(r['n']) for r in data)
        if for_step:
            print('Fig. 9b: step %d: %.2f bits/value, %.2f ns/value' % (v,sizes[v],mean(float(r['decode']) for r in data)))
    if not for_step:
        print(param,'default vs minimum: %.3f%%' % (100*(sizes[8]/min(sizes.values())-1)))
if archive:
    print('Table 6: RAM/NOR, ratio, write and read us/value')
    for r in rows('board/codec_summary.csv'):
        print(r['algorithm'],r['medium'],*(f'{float(r[k]):.2f}' for k in ['ratio_mean','encode_us_per_value_mean','decode_us_per_value_mean']))
    print('Table 7: encoder code and combined footprint (bytes)')
    for r in rows('board/memory_paper.csv'):
        print(r['algorithm'],r['encode_code'],r['total_excluding_heap'])
    print('Recovery: host interruption counts; longest observed NOR times')
    for r in rows('analysis/recovery.csv'):
        print(r['method'],r['phase'],r['interruptions'])
    for r in rows('board/recovery_summary.csv'):
        print(r['algorithm'], '%.3f ms' % (float(r['max_us'])/1000))
