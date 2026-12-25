# F-Dec: Source-Side Lossless Compression of Floating-Point Time Series for IoT Systems

F-Dec is a lossless streaming compressor for floating-point time series on resource-constrained IoT devices. It encodes each reading as it arrives, using a small, fixed amount of memory per stream. A device can write compressed readings locally and upload them later.

This repository accompanies the paper **F-Dec: Source-Side Lossless Compression of Floating-Point Time Series for IoT Systems**. It contains the C implementation, benchmarks, measurements, and scripts for reproducing the paper’s figures and tables.

## How it works

F-Dec chooses a decimal scale for each reading. For example, at a scale of 0.01, the readings 24.01 and 24.00 become 2401 and 2400. The encoder stores the exponent once for the run and encodes the change as −1. It can keep the same scale through brief changes in precision without knowing the sensor’s resolution in advance.

The two formats trade compression ratio for decoding speed:

| Format | Mean compression ratio | PC encode (ns/value) | PC decode (ns/value) |
| --- | ---: | ---: | ---: |
| [F-Dec](compress/fdec/fdec.h) | 5.29× | 28.83 | 6.19 |
| [F-Dec-DO](compress/fdec/fdec_decopt.h) | 3.89× | 19.33 | 1.73 (AVX2) |

These are averages across the paper’s 23 series. F-Dec-DO changes the output layout so a server can decode several integers at once. Its generic C decoder takes 4.36 ns/value on the same compressed data. See the [full comparison](results/README.md#main-comparison-at-a-glance) for the other methods and device measurements.

The [C implementation](compress/fdec/) exposes a per-sample API. For F-Dec, call `fdec_init`, then `fdec_append` for each reading, and `fdec_finish` at the end of the stream. `fdec_compress` wraps this sequence for an array, and `fdec_decompress` reconstructs the series.

## Reproduce the paper’s results

Run commands from the repository root. The [results index](results/README.md) maps each figure and table to its source files. The paper’s measurements are in `results/`; new runs and generated figures go to `build/`.

### 1. Inspect the results and regenerate the figures

With Python 3.10+ and GNU Make, run `make report` to print the main results from the archived measurements. To regenerate the figures, install the Python dependencies:

```sh
python3 -m venv .venv
. .venv/bin/activate
python -m pip install -r requirements.txt
make plots       # Figures 3 and 7–9, plus numerical rows for Tables 4–7
make diagrams    # Figures 1, 2 and 4–6; requires LibreOffice Impress
```

`make figures` runs both targets. The PDFs and LaTeX table rows appear in `build/figures/`. You can also run `python3 figures/plot.py` and `python3 figures/diagrams.py` separately. Both work without raw datasets, a C compiler, or LaTeX. The [editable diagrams](figures/ppt/) are in PowerPoint format.

### 2. Run the PC experiments

Use Linux on an x86-64 CPU with AVX2, GCC, binutils, `taskset`, and the Python environment above. The paper used GCC 13.3 on an Intel Core i9-13900HX.

The PC benchmark compares F-Dec and F-Dec-DO with Chimp, Elf, SElf\*, and DeXOR. It also compares three decimal converters within F-Dec: F-Dec’s own converter, PDE, and Ryū. The [Elf and SElf\* C ports](THIRD_PARTY.md#elf-and-selfstar) are included by permission for noncommercial use only.

```sh
make download WITH_ELF=1   # Fetch the 23 input CSVs (see Dataset sources below)
make reproduce             # Prepare inputs, compile, benchmark, and verify
```

`WITH_ELF=1` selects the 21 **datasets** hosted by Elf. Check the [dataset terms](#dataset-sources) before using them. If you already have all 23 CSVs, skip the download and run `make reproduce DATA=/path/to/DATA`. To select a logical CPU, add `CPU=N` to the command; the default is the first available CPU.

For a shorter run, use `make prepare` followed by `make pc`. The full `make reproduce` target runs these steps in order:

| Command | Experiment or output |
| --- | --- |
| `make prepare` | Verify the input series and generate `build/input/` and board headers. |
| `make pc` | Measure compression and decompression, check round trips, and compare converters (Tables 4–5, Figure 9a). |
| `make analysis` | Analyze decimal scales, integer differences, and the effect of scale reuse (Table 2, Figure 3, Table 5, Figure 7). |
| `make widths` | Sweep 100 width parameter settings across all 23 series (§5.4, Figure 9b). |
| `make recovery` | Simulate interruptions between byte writes for both formats (§5.5). |
| `make rodata` | Measure read-only data for each isolated converter (Table 5). |
| `make verify` | Check deterministic results against the archive and summarize the new measurements. |

### 3. Run the device experiments

The [board guide](board/README.md) covers the STM32H750 build, W25Q256 NOR setup, timing, recovery, and memory analysis (Tables 6–7 and Figure 8). Start with `make prepare` to generate the device inputs. The board uses the first 1,000–2,000 values of each series, 41,200 values in total.

To regenerate the plots from a complete run, place `codec_summary.csv`, `codec_by_dataset.csv`, and `memory_paper.csv` in `build/board/` and run `RESULTS=build make plots`.

## Dataset sources

`make download` fetches the two PhysioNet files. `make download WITH_ELF=1` fetches all 23. The downloader checks [SHA-256 hashes](results/input/raw.sha256) and skips verified files on subsequent runs. The default directory is `build/raw/`. For a different location, pass the same `DATA=/path/to/DATA` to the download and experiment commands.

| Path relative to `DATA` | Paper input | Source and terms |
| --- | --- | --- |
| `Elf/*.csv` | 21 single-column series listed in the [manifest](results/input/inputs.csv) | [ElfTestData, revision 64e0d60](https://github.com/Spatio-Temporal-Lab/elf/tree/64e0d6004be322d9d8eaf9931e371df202f1a0eb/src/test/resources/ElfTestData). We found no common data license; check the original providers’ terms. |
| `s10_run.csv` | Run-accel, column `a_x` | [Pulse Transit Time PPG 1.1.0](https://doi.org/10.13026/jpan-6n92), [ODbL 1.0](https://physionet.org/content/pulse-transit-time-ppg/view-license/1.1.0/) |
| `01_MNTRL_MC_V1_pos.csv` | Actuator-X, column `Actuator_pos_X` | [One-legged stand study 1.0](https://doi.org/10.13026/46hn-6b25), [CC BY 4.0](https://physionet.org/content/olst-mocap-forceplate-radar/view-license/1.0/) |

The result files use `Multi-motion` for Run-accel and `Pulse-transit` for Actuator-X. Preparation removes 11,679 NaNs from 1,943,405 readings and verifies the remaining 1,931,726 binary64 values. The PC benchmark truncates each series to a multiple of 1,000, leaving 1,925,000 values. Recovery tests can use the full filtered series. Round-trip checks treat positive and negative zero as equal.

## Measurement details

**Compression.** For a file with *n* values and *B* compressed bytes, including metadata and padding, the compression ratio is `8n/B` and the cost in bits per value is `8B/n`. We average each metric separately across files, giving each series equal weight.

**Timing.** The driver builds each method twice with `-O3 -ffp-contract=off`. Encoding uses `-fno-tree-vectorize -mno-avx -mno-avx2`; decoding uses `-ftree-vectorize -mavx2`. Both builds must produce identical streams. The generic F-Dec-DO decoder allows compiler vectorization but uses no explicit SIMD kernel. Each build runs two warm-ups and ten timed trials using thread CPU time. Encoding includes initialization, appends, and finalization. Decoding reconstructs the entire series. File I/O, clearing storage, and validation are outside the timed regions.

**Parameters.** The main experiments use a scale reuse limit of four, width reduction thresholds of eight codes and eight bits, and four-bit width increments for F-Dec-DO. The reuse sweep uses 256 to represent an unrestricted run. Table 5 measures each converter within the full codec. Its read-only data row comes from separate `-Os` builds with vectorization disabled, section garbage collection, and link-time optimization.

## Optional Java validation

To repeat the Java/C checks in §5.1, use JDK 21 and the upstream revisions listed in [THIRD_PARTY.md](THIRD_PARTY.md). Run `make prepare` first.

```sh
# CP contains dsiutils 2.7.0 and fastutil 8.5.8 jars separated by ':'
python3 tests/java_wire/compare.py build/input --elf external/elf --selfstar external/SElfStar \
  --classpath "$CP" --require-match --output build/java-wire.csv
# Footnote only, using the separate upstream strict revision:
python3 tests/dexor/strict.py external/DeXOR-strict build/input > build/dexor-footnote.csv
```

The first command compares the C and Java streams byte for byte and verifies both decoders for Chimp, Elf, and SElf\*. Use `--archived-c` instead of `--require-match` to check Java output against the archived C hashes. The second command reproduces the DeXOR strict-mode comparison in the footnote. Table 4 uses the checked C implementation.

## License

**Paper authors:** WANG Junyang, HUANG Hao, PAN Yanqi, ZOU Xiangyu, and XIA Wen.

The original F-Dec code is released under the [Apache License 2.0](LICENSE). The [Elf and SElf\* ports and their shared decimal helpers](LICENSES/Elf-SElfStar.txt) are included under separate, noncommercial permission. See [NOTICE](NOTICE) and [third-party software](THIRD_PARTY.md) for attribution and licensing details. Datasets retain their own terms.
