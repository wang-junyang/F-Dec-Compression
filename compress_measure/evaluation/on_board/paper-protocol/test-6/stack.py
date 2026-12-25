"""Static call paths for the reviewed test-6 AXF only; run with python3 -B."""
import argparse
import csv
import hashlib
import sys
from pathlib import Path
from functools import lru_cache
here = Path(__file__).resolve().parent
sys.path.insert(0, str(here.parent))
from analyze_memory import read_graph, CONFIG, INDEX

parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument('--obj', type=Path, required=True)
parser.add_argument('--output', type=Path, default=here)
args = parser.parse_args()
for line in (here / 'build-artifacts.sha256').read_text().splitlines():
    sha, name = line.split()
    if name.endswith(('.axf', '.htm')) and hashlib.sha256((args.obj / name).read_bytes()).hexdigest() != sha:
        raise ValueError('Recheck assembly for this build')
n = read_graph(args.obj / 'NORENV.htm')
with (args.output / 'memory_summary.csv').open() as stream:
    memory = {r['algorithm']: r for r in csv.DictReader(stream)}
with (args.output / 'memory_type_sizes.csv').open() as stream:
    types = {r['name']: int(r['size']) for r in csv.DictReader(stream)}


def key(name):
    k, = [k for k, x in n.items() if x['name'] == name]
    return k


# Only use tail edges verified against the linked Thumb instructions.
tails=set(map(tuple, [s.split() for s in '''read_medium W25QXX_Read
write_medium W25QXX_Write_NoCheck
W25QXX_Write_Page W25QXX_Wait_Busy
decode_raw __aeabi_memset
nor_flash_read __aeabi_memset
get_end get_end_hp
decode_value decode_exception
read_field reverse_bits
java_round java_long
java_long __aeabi_d2lz
truncate_value java_long
restore_value restore_double_inexact
advance prepare_group
advance finish_block
start_block prepare_group
chimp_finish buffer_commit
elf_finish buffer_commit'''.splitlines()]))


@lru_cache(None)
def depth(k, mode, first=False, small=False, end=False):
    # Runtime aliases and the integer formatter for "1e%d" in this image.
    if k == '[fa]':
        return 4, '_memset(4)'
    if k == '[f3]':
        return depth(key('_printf_int_dec'), mode)
    r = n[k]
    a, frame, calls = r['name'], r['frame'], list(r['calls'])
    if a in ('_generate_huffman_codes', 'destroy_huffman_tree'):
        # 17 leaves: at most 16 edges, the root and a terminal null call.
        return 18 * frame, f'{a}(18x{frame})'
    if a == '__aeabi_ldivmod':
        calls.append(key('_ll_udiv'))
    if a == '__aeabi_memcpy':
        frame = max(8, frame)

    # Resolve media callbacks. True marks jumps after restoring SP.
    indirect = {}
    if mode != 'core':
        if a in ('buffer_read', 'java_bits_read', 'nor_flash_read', 'nor_flash_view', 'scan_view', 'decode_raw'):
            indirect['read_medium_burst' if mode == 'burst' else 'read_medium'] = False
        if a == 'buffer_commit' and frame == 24:
            indirect['write_medium'] = False
        if a == 'nor_flash_write':
            indirect['write_medium'] = True
        if a == 'program_mask':
            indirect['program_block' if mode == 'index' else 'program_medium'] = False
        if a == 'program_block':
            indirect['program_medium'] = True
        if a == 'fdec_decopt_index_append':
            indirect['program_medium'] = False
    calls.extend(key(x) for x in indirect)
    best = (frame, f'{a}({frame})')
    for c in calls:
        b = n.get(c, {}).get('name', c)
        if b == 'abort' or (first and a == 'extract_decimal' and b == '__hardfp_log10'):
            continue
        if (small and a == 'elf_power10') or (end and a == 'erase' and b == 'elf_alpha_beta'):
            continue
        size, path = depth(c, mode, a == 'initialize_reference', a == 'elf_sp',
                           a == 'elf_finish' or (end and a == 'append_value'))
        tail = (indirect.get(b, False) or (a, b) in tails or
                (a == 'append_value' and frame == 16 and b == 'buffer_commit' and r['file'] == 'elf.o'))
        total = size if tail else frame + size
        if total > best[0]:
            best = total, f'{a}({"tail" if tail else frame}) > {path}'
    return best


config = {'binary64': ('', '', ('encode_raw',), ('decode_raw',)), **CONFIG, **INDEX}
with (args.output / 'stack.csv').open('w', newline='') as out, \
     (args.output / 'paths.txt').open('w') as log, \
     (args.output / 'memory_paper.csv').open('w', newline='') as summary:
    w, table = csv.writer(out), csv.writer(summary)
    w.writerow(['algorithm', 'operation', 'keil_known', 'core', 'state', 'core_plus_state', 'nor', 'nor_plus_state'])
    table.writerow(['algorithm', 'encode_code', 'decode_code', 'unique_code', 'static',
                    'estimated_encode_stack', 'estimated_decode_stack', 'total_excluding_heap'])
    for name, (_, _, enc, dec) in config.items():
        estimates = []
        for i, roots in enumerate([enc, dec]):
            op = ('tail' if name in INDEX else 'decode') if i else 'encode'
            state = int(memory[name]['encoder_state']) if not i and name in memory else 0
            ks = list(map(key, roots))
            vals = []
            for mode in ['core', ('burst' if i else 'index') if name in INDEX else 'nor']:
                size, path = max(depth(k, mode) for k in ks)
                vals.append(size)
                print(name, op, mode, size, path, file=log)
            estimates.append(vals[0] + state)
            w.writerow([name, op, max(n[k]['depth'] for k in ks), vals[0], state, estimates[-1], vals[1], vals[1] + state])
        if name not in CONFIG:
            continue
        row = memory[name]
        code = int(row['code_total_unique'])
        io = types['nor_flash_dev' if name == 'F-Dec-DO-scalar' else 'bits_buffer']
        static = io + sum(int(row[k]) for k in ('object_RO_data', 'object_RW_data', 'object_ZI_data'))
        table.writerow([name, row['code_encode'], row['code_decode_or_tail_recovery'], code, static,
                        *estimates, code + static + max(estimates)])
