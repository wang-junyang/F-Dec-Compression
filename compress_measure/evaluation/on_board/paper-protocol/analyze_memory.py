#!/usr/bin/env python3
"""Summarize the linked board codec footprints from ELF, armlink, and DWARF."""
import argparse
import csv
from html import unescape
from pathlib import Path
import re
import subprocess

CONFIG = {
    'Chimp': ('chimp.o', 'chimp_encoder', ('chimp_init', 'chimp_append', 'chimp_finish', 'buffer_init'), ('chimp_decompress',)),
    'Elf': ('elf.o', 'elf_encoder', ('elf_init', 'elf_append', 'elf_finish', 'buffer_init'), ('elf_decompress',)),
    'SElf*': ('selfstar.o', 'selfstar_encoder', ('selfstar_init', 'selfstar_append', 'selfstar_finish', 'buffer_init'), ('selfstar_decompress',)),
    'DeXOR-checked': ('dexor.o', 'dexor_state', ('dexor_init', 'dexor_append', 'dexor_finish', 'buffer_init'), ('dexor_decompress_with_options',)),
    'F-Dec': ('fdec.o', 'fdec_encoder', ('fdec_init', 'fdec_append', 'fdec_finish', 'buffer_init'), ('fdec_decompress',)),
    'F-Dec-DO-scalar': ('fdec_decopt.o', 'fdec_decopt_writer', ('fdec_decopt_open_device', 'fdec_decopt_append'), ('fdec_decopt_recover_device',)),
}
INDEX = {
    'F-Dec+index': ('fdec_index.o', 'fdec_index_writer', ('fdec_index_open', 'fdec_index_append'), ('fdec_index_tail_device',)),
    'F-Dec-DO+index': ('fdec_decopt_index.o', 'fdec_decopt_index_writer', ('fdec_decopt_index_open_device', 'fdec_decopt_index_append'), ('fdec_decopt_index_tail_device',)),
}
PROJECT = {r[0] for r in (*CONFIG.values(), *INDEX.values())} | {'utils.o'}


def read_graph(path):
    text = path.read_text(encoding='ascii')
    head = re.compile(r'<P><STRONG><a name="(\[[0-9a-f]+\])"></a>(.*?)</STRONG> \((Thumb|ARM), (\d+) bytes, Stack size (\d+) bytes, ([^\s()]+)\(')
    nodes = {}
    all_entries = list(re.finditer(r'<P><STRONG>', text))
    for begin, end in zip(all_entries, all_entries[1:] + [None]):
        part = text[begin.start():end.start() if end else None]
        m = head.match(part)
        if not m:
            continue
        addr, name, _, size, frame, file = m.groups()
        name = unescape(name)
        calls = re.search(r'\[Calls\]<UL>(.*?)</UL>', part, re.S)
        depth = re.search(r'Max Depth = ([0-9]+)([^<\n\r]*)', part)
        nodes[addr] = dict(name=name, size=int(size), file=file,
                           frame=int(frame), depth=int(depth[1]) if depth else int(frame),
                           unknown=bool(depth and 'Unknown' in depth[2]),
                           calls=re.findall(r'href="#(\[[0-9a-f]+\])"', calls[1]) if calls else [])
    return nodes


def linked_symbols(path):
    text = subprocess.check_output(['arm-none-eabi-readelf', '-sW', path], text=True)
    return [(m[2], int(m[1])) for m in re.finditer(r'\s[0-9a-f]+\s+(\d+)\s+FUNC\s+\S+\s+\S+\s+\S+\s+(\S+)', text)]


def object_data(path):
    text = path.read_text(encoding='ascii').split('Image component sizes', 1)[1]
    rx = re.compile(r'^\s*(\d+)\s+(\d+)\s+(\d+)\s+(\d+)\s+(\d+)\s+\d+\s+(\S+\.o)\s*$', re.M)
    return {m[6]: tuple(map(int, m.groups()[:5])) for m in rx.finditer(text) if m[6] in PROJECT}


def data_sizes(path):
    names = sorted({v[1] for v in (*CONFIG.values(), *INDEX.values())} |
                   {'bits_buffer', 'nor_flash_dev', 'nor_flash_window', 'dexor_options'})
    cmd = ['gdb-multiarch', '-nx', '-batch', path]
    for name in names:
        cmd += ['-ex', f'printf "{name} %u\\n", sizeof(struct {name})']
    out = subprocess.check_output(cmd, text=True)
    sizes = {m[1]: int(m[2]) for m in re.finditer(r'^(\w+) (\d+)$', out, re.M)}
    assert sizes.keys() == set(names), out
    return sizes


def save(path, rows):
    with path.open('w', newline='') as f:
        writer = csv.DictWriter(f, list(rows[0]))
        writer.writeheader()
        writer.writerows(rows)


def main():
    ap = argparse.ArgumentParser(description=__doc__)
    root = Path(__file__).resolve().parent
    ap.add_argument('--obj', type=Path, required=True, help='Original Keil OBJ directory')
    ap.add_argument('--output', type=Path, default=root)
    args = ap.parse_args()
    nodes = read_graph(args.obj / 'NORENV.htm')
    project = {key: n for key, n in nodes.items() if n['file'] in PROJECT and not n['name'].startswith('__ARM_')}
    syms = linked_symbols(args.obj / 'NORENV.axf')
    from collections import Counter
    assert not (Counter((n['name'], n['size']) for n in project.values()) - Counter(syms)), 'armlink call graph and ELF symbols differ'
    data = object_data(args.obj / 'NORENV.map')
    assert set(data) == PROJECT
    types = data_sizes(args.obj / 'NORENV.axf')

    def reachable(root_names):
        todo = [key for key, node in project.items() if node['name'] in root_names]
        assert len(todo) == len(root_names), root_names
        seen = set()
        while todo:
            key = todo.pop()
            if key not in seen and key in project:
                seen.add(key)
                todo.extend(project[key]['calls'])
        return seen

    def depth(roots):
        return max(n['depth'] for n in project.values() if n['name'] in roots), any(n['unknown'] for n in project.values() if n['name'] in roots)

    funcs = []
    summary = []
    for algorithm, (file, typename, writers, readers) in {**CONFIG, **INDEX}.items():
        enc, dec = reachable(writers), reachable(readers)
        s = lambda keys: sum(project[k]['size'] for k in keys)
        for k in sorted(enc | dec, key=lambda k: (project[k]['file'], project[k]['name'])):
            n = project[k]
            funcs.append(dict(algorithm=algorithm, function=n['name'], obj=n['file'], symbol_bytes=n['size'],
                              encode=int(k in enc), decode_or_tail_recovery=int(k in dec), own_stack_frame=n['frame']))
        es, eu = depth(writers)
        ds, du = depth(readers)
        summary.append(dict(algorithm=algorithm, code_encode=s(enc), code_decode_or_tail_recovery=s(dec),
                            code_shared=s(enc & dec), code_total_unique=s(enc | dec),
                            entry_stack_encode_known=es, entry_stack_encode_unknown=int(eu),
                            entry_stack_decode_or_tail_known=ds, entry_stack_decode_or_tail_unknown=int(du),
                            encoder_state=types[typename], code_object=file,
                            object_RO_data=data[file][2], object_RW_data=data[file][3], object_ZI_data=data[file][4]))
    args.output.mkdir(parents=True, exist_ok=True)
    save(args.output / 'memory_summary.csv', summary)
    save(args.output / 'memory_functions.csv', funcs)
    save(args.output / 'memory_type_sizes.csv', [dict(name=n, size=s) for n, s in sorted(types.items())])
    print('Code symbol sizes cross-checked against the final ELF; static stack entries are not runtime peaks.')


if __name__ == '__main__':
    main()
