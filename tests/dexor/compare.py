#!/usr/bin/env python3
"""Check decoded values and logical bit counts against the pinned Java DeXOR."""

import argparse
import csv
import io
import os
from pathlib import Path
import struct
import sys
import subprocess
import tempfile


HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[1]
JAVA = HERE / "java"
REVISION = "06128b3df57cc1e8c53681231e235e22eb508c8d"
JAVA_SOURCES = (
    "algorithms/Encoder.java", "algorithms/Decoder.java", "enums/DataTypeEnums.java",
    "utils/StreamWriter.java", "utils/StreamReader.java", "algorithms/DeXOR/DeXORTools.java",
    "algorithms/DeXOR/encoder/DoubleDeXOREncoder.java",
    "algorithms/DeXOR/decoder/DoubleDeXORDecoder.java",
)


def run(*args, env=None):
    return subprocess.run(args, check=True, text=True, stdout=subprocess.PIPE, env=env).stdout


def rows(text):
    return {Path(row[-1]): row[:-1] for row in csv.reader(io.StringIO(text), delimiter="\t")}


def count_differences(left, right):
    left, right = left.read_bytes(), right.read_bytes()
    if len(left) != len(right):
        raise ValueError(f"decoded length mismatch: {len(left)} vs {len(right)} bytes")
    if left == right:
        return 0
    return sum(a != b for a, b in zip(struct.iter_unpack("<Q", left), struct.iter_unpack("<Q", right)))


REVERSED_BYTES = bytes(int(f"{i:08b}"[::-1], 2) for i in range(256))


def same_stream(java, c, bits):
    java = java.read_bytes()
    c = c.read_bytes().translate(REVERSED_BYTES)
    whole, tail = divmod(bits, 8)
    if len(java) != len(c) or len(java) != whole + bool(tail):
        return False
    if not tail:
        return java == c
    return java[:whole] == c[:whole] and (java[-1] ^ c[-1]) >> (8 - tail) == 0
