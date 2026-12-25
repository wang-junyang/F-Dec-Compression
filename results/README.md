# Index of archived evidence

All paths below are relative to `results/`. No fresh measurements are mixed into these records. Auxiliary identifiers, counts, denominators, hashes and checks are retained to verify the plotted values. `make report` prints the main results. For machine-readable per-series metrics and exact unrounded means use the CSV/JSON sources below.

| Paper | Source | Interpretation |
|---|---|---|
| Fig. 1, 2, 4–6 | `../figures/ppt/` | Schematics, not timing results. |
| Table 1 | `../report.py` | Example numerical fields: 64, 49, 9, 9 and 3 bits, no metadata or padding. |
| Fig. 3 and Table 2 | `analysis/paper-results.json`, `analysis/pairs.csv` | At most 15 significant digits in the shortest round-trip decimal. Break chains at zeros and ineligible samples. Width similarity averages series percentages; the scale adjustment counts pool pairs. |
| Table 3 | `analysis/prefix.csv` | Wire specification, not measured data. |
| Table 4, Fig. 9a | `pc/files.csv` | `scalar` is the generic DO decoding control; `avx2` is the DO row. Both share the same bytes. `encode` and `decode` are ns/value. |
| §5.1 validation | `pc/java-wire.csv`, `pc/dexor-footnote.csv` | The Java/C checks and the separate strict-mode comparison (2.67×), not additional main-table entries. |
| Table 5 | `pc/conversion-files.csv`, `analysis/converter-audit.json`, `analysis/rodata.csv` | Independent timing; candidate widths use the common successful positions. Exponent changes exclude same-scale continuations. The last row is isolated `.rodata` in bytes. |
| Fig. 7, §5.4 | `analysis/reuse.csv`, `analysis/widths.csv` | Run limit and two independent width thresholds. `other_bits` includes padding. No timing cell is needed for the shrink thresholds. |
| Table 6, Fig. 8 | `board/codec_summary.csv`, `board/codec_by_dataset.csv` | Mean per-file medians, µs/value. Figure 8 uses only the NOR results for raw, F-Dec and DO, subtracting raw write time. |
| Table 7, §5.5 | `board/memory_paper.csv`, `board/state.csv` | Bytes. Combined = unique project code + static + max(encode stack, decode stack); not peak RAM. |
| §5.5 recovery | `analysis/recovery.csv`, `board/recovery_summary.csv` | Host interruption counts and missing-sample bounds vs. device NOR maxima. Dataset names identify firmware builds, not distinct recovery traces. |
| Fig. 9b | `analysis/widths.csv` | Separate AVX2 timing sweep; its four-bit measurement need not equal Table 4. |

`input/inputs.csv` authenticates the filtered files **before** the benchmark truncation. All tables and plots use the main paper methods only. Renderer-generated `.tex` files contain the numerical rows and column key for Tables 4–7, excluding the separately supplied `.rodata` line.

## Main comparison at a glance

The host times are ns/value. The last two columns include W25Q256 access on shorter board prefixes and use µs/value. The device decoder is scalar even in the DO row.

| Method | Mean ratio | Host encode | Host decode | NOR write | NOR read |
|---|---:|---:|---:|---:|---:|
| Chimp | 1.45 | 11.53 | 20.56 | 56.99 | 14.96 |
| Elf | 3.63 | 26.31 | 34.40 | 50.46 | 10.10 |
| SElf* | 4.09 | 30.93 | 37.47 | 50.77 | 9.75 |
| DeXOR | 4.13 | 106.14 | 24.12 | 56.48 | 8.89 |
| F-Dec | 5.29 | 28.83 | 6.19 | 50.04 | 7.27 |
| F-Dec-DO (AVX2 on host) | 3.89 | 19.33 | 1.73 | 85.46 | 9.25 |

F-Dec leads on 20 of 23 series. Its mean ratio exceeds DeXOR's by 28.1%. At R=4 it uses 19.66 rather than 24.38 bits/value at R=0. The alternative layout uses 24.29 bits/value (+23.6%). Its generic decoder takes 4.36 ns/value, so the 3.58× overall speedup includes a 2.52× speedup on the same DO bytes. Speedups use unrounded series means.
