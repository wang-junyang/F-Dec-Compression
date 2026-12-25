#!/usr/bin/env python3
"""Compare physical wire bytes with the pinned upstream Java encoders."""
import argparse
import hashlib
import csv
from ctypes import string_at, addressof, c_double, memset
from pathlib import Path
import subprocess
import sys
import tempfile
from struct import Struct

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT))
import ctypes as C
from compress_measure.stream_stats.support import Buffer

ALGORITHMS = ("chimp", "elf", "selfstar")
BLOCK_BYTES = 1000 * 8
HEADER = Struct(">IIII")


def compare(algorithm, source, reference, library, name, archived):
    data = source.read_bytes()
    if library is not None:
        codec = C.CDLL(str(library))
        encode = getattr(codec, algorithm + '_compress')
        decode = getattr(codec, algorithm + '_decompress')
        encode.argtypes = decode.argtypes = [C.POINTER(Buffer), C.POINTER(c_double), C.c_size_t]
        encode.restype = decode.restype = None
    chunks = [data] if algorithm == "selfstar" else (
        data[i:i + BLOCK_BYTES] for i in range(0, len(data), BLOCK_BYTES)
    )
    java_wire, java_wrong, java_payload, java_unchecked = bytearray(), 0, 0, 0
    offset = 0
    while offset < len(reference):
        bits, length, wrong, unchecked = HEADER.unpack_from(reference, offset)
        offset += HEADER.size
        java_wire.extend(reference[offset:offset + length])
        java_payload += bits
        java_wrong += wrong
        java_unchecked += unchecked
        offset += length

    if library is None:
        return dict(algorithm=algorithm, dataset=name, values=len(data)//8,
                    java_bytes=len(java_wire), java_wrong=java_wrong, java_unchecked=java_unchecked,
                    matches_archived_c=int(hashlib.sha256(java_wire).hexdigest()==archived))

    c_wire, c_bits, c_wrong = bytearray(), 0, 0
    buf = Buffer()
    for chunk in chunks:
        # Reset only the occupied test region, not all 128 MiB of the simulator.
        memset(addressof(buf.flash), 255, 16 * (len(chunk) // 8) + 64)
        buf.flash_cursor = buf.buf_pos = 0
        memset(buf.buf, 255, len(buf.buf))
        values = (c_double * (len(chunk) // 8)).from_buffer_copy(chunk)
        encode(C.byref(buf), values, len(values))
        c_bits += buf.flash_cursor
        c_wire.extend(string_at(addressof(buf.flash), (buf.flash_cursor + 7) // 8))
        buf.flash_cursor, buf.buf_pos = 0, len(buf.buf)*8
        output = (c_double * len(values))()
        decode(C.byref(buf), output, len(values))
        decoded = bytes(output)
        c_wrong += sum(chunk[i:i + 8] != decoded[i:i + 8] for i in range(0, len(chunk), 8))
    first = next((i for i, (a, b) in enumerate(zip(c_wire, java_wire)) if a != b), None)
    if first is None and len(c_wire) != len(java_wire):
        first = min(len(c_wire), len(java_wire))
    first_bit = ""
    if first is not None and first < min(len(c_wire), len(java_wire)):
        first_bit = 8 * first + 8 - (c_wire[first] ^ java_wire[first]).bit_length()
    return dict(algorithm=algorithm, dataset=name, values=len(data) // 8, c_bits=c_bits,
                c_bytes=len(c_wire), c_sha256=hashlib.sha256(c_wire).hexdigest(), java_payload_bits=java_payload, java_bytes=len(java_wire),
                first_different_byte=first, first_different_bit=first_bit,
                c_wrong=c_wrong, java_wrong=java_wrong, java_unchecked=java_unchecked)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("dataset_dir", type=Path)
    parser.add_argument("--elf", type=Path, default=ROOT / "external/elf")
    parser.add_argument("--selfstar", type=Path, default=ROOT / "external/SElfStar")
    parser.add_argument("--classpath", required=True, help="paths to jars used by the two pinned repositories")
    parser.add_argument("--algorithm", choices=ALGORITHMS, action="append")
    parser.add_argument('--archived-c', action='store_true', help='check Java bytes against stored C digests instead of local ports')
    parser.add_argument("--output", type=Path, required=True)
    parser.add_argument("--require-match", action="store_true",
                        help="require equal wire bytes and complete, correct C and Java round trips")
    args = parser.parse_args()
    for upstream, submodule in ((args.elf, "elf"), (args.selfstar, "SElfStar")):
        expected = {"elf": "64e0d6004be322d9d8eaf9931e371df202f1a0eb",
                    "SElfStar": "912d2fe5ccc7a30165c146e900bb7cc39cf50b8b"}[submodule]
        actual = subprocess.check_output(["git", "rev-parse", "HEAD"], cwd=upstream, text=True).strip()
        if actual != expected:
            parser.error(f"{upstream}: expected {expected}, got {actual}")
    with tempfile.TemporaryDirectory(prefix="fdec-java-wire-") as temp:
        scratch = Path(temp)
        datasets = []
        with (args.dataset_dir / 'manifest.csv').open() as manifest:
            for i, row in enumerate(csv.DictReader(manifest)):
                path = scratch / f'input{i}.bin'
                path.write_bytes((args.dataset_dir / row['file']).read_bytes()[:8*int(row['main_table_values'])])
                datasets.append((row['dataset'], path))
        roots = [p / "src/main/java" for p in (args.elf, args.selfstar)]
        cp = args.classpath
        subprocess.run(["java", str(ROOT / "tests/dexor/java/Build.java"), "-cp", cp, "-proc:none",
                        "-sourcepath", ":".join(map(str, roots)), "-d", temp,
                        str(Path(__file__).with_name("Reference.java"))], check=True)
        with (ROOT/'results/pc/java-wire.csv').open() as f:
            hashes = {(r['algorithm'],r['dataset']): r['c_sha256'] for r in csv.DictReader(f)}
        rows = []
        for algorithm in args.algorithm or ALGORITHMS:
            src = ROOT / 'compress'
            lib = scratch / (algorithm+'.so')
            if args.archived_c:
                lib = None
            else:
                subprocess.run(['gcc', '-shared', '-fPIC', '-O3', '-ffp-contract=off', '-iquote', src,
                            src/algorithm/(algorithm+'.c'), src/'utils.c', '-lm', '-o', lib], check=True)
            subprocess.run(["java", "-cp", f"{temp}:{cp}", "Reference", algorithm, temp,
                            *(str(p) for _, p in datasets)], check=True, timeout=300)
            for i, (name, p) in enumerate(datasets):
                rows.append(compare(algorithm, p, (scratch / str(i)).read_bytes(),
                                    lib, name, hashes[algorithm,name]))
    with args.output.open("w", newline="") as stream:
        writer = csv.DictWriter(stream, fieldnames=rows[0].keys(), lineterminator='\n')
        writer.writeheader()
        writer.writerows(rows)
    if args.archived_c:
        return int(any(not r['matches_archived_c'] or r['java_wrong'] or r['java_unchecked'] for r in rows))
    if args.require_match and any(r["first_different_byte"] is not None or r["c_wrong"] or r["java_wrong"] or r["java_unchecked"]
                                 for r in rows):
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
