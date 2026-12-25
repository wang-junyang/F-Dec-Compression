# Sources and redistribution boundaries

The F-Dec authors' original contributions are offered under [Apache-2.0](LICENSE).
Third-party implementations, datasets, and board support software have separate terms.

## Included source

* [Ryū, Ulf Adams](https://github.com/ulfjack/ryu/tree/4c0618b0e44f7ef027ebae05d2cc7812048f7c8f), Apache-2.0 or Boost-1.0; we use the Apache option. All three `vendor/ryu` trees retain upstream headers and both license texts. The PC and board copies use local includes and support a decimal-only build; the isolated converter uses upstream's full tables. The tuple adapters and DeXOR decimal helpers reuse Ryū internals. Do not separately compile the included `d2s.c`.
* [DeXOR](https://github.com/SuDIS-ZJU/DeXOR/tree/06128b3df57cc1e8c53681231e235e22eb508c8d), [MIT notice](LICENSES/DeXOR-MIT.txt). The PC and board C ports retain the notice. The main measurements use one reference, rho=8, skipping disabled, integer combination when possible, reconstruction and field-width checks and exception fallback. The [strict revision](https://github.com/SuDIS-ZJU/DeXOR/tree/28cadc2c06ac0e447eb26e1e6ae42303aed15cb6) is only a footnote comparison. No upstream Java implementation is bundled.
* [Chimp by Panagiotis Liakos](https://github.com/panagiotisl/chimp), [Apache-2.0](https://github.com/panagiotisl/chimp/blob/main/LICENCE.md). The C ports add per-sample appends, use local bit I/O and match Chimp framing in the pinned Elf comparison. No Elf Java sources are included.
* The PDE path implements the per-value idea from [BtrBlocks](https://github.com/maxi-k/btrblocks) with a cached scale, in the F-Dec pipeline; it is not the BtrBlocks library or a benchmark of that system. See the [MIT notice](LICENSES/BtrBlocks-MIT.txt). No upstream BtrBlocks source tree is vendored.
* The non-paper `NO_LIBM` helpers adapted from [musl](https://git.musl-libc.org/cgit/musl/) are **not included**. The remaining math header contains the project's power-of-ten and exponent logic. The PC uses the system math library.

## Elf and SElfStar

The authors granted permission to include these C adaptations in the F-Dec research repository **for noncommercial use only**. This permission covers the PC and board ports and their shared decimal helpers, not the datasets. See [the permission notice](LICENSES/Elf-SElfStar.txt) for the file list, attribution, and full citations.

| Method | Upstream Java revision | Paper |
|---|---|---|
| Elf | [Spatio-Temporal-Lab/elf · 64e0d60](https://github.com/Spatio-Temporal-Lab/elf/tree/64e0d6004be322d9d8eaf9931e371df202f1a0eb) | [Elf: Erasing-Based Lossless Floating-Point Compression](https://doi.org/10.14778/3587136.3587149) |
| SElf\* | [Spatio-Temporal-Lab/SElfStar · 912d2fe](https://github.com/Spatio-Temporal-Lab/SElfStar/tree/912d2fe5ccc7a30165c146e900bb7cc39cf50b8b) | [Adaptive Encoding Strategies for Lossless Floating-Point Compression](https://doi.org/10.1109/JIOT.2025.3554999) |

The benchmarks build the C ports directly. The [Java comparison](README.md#optional-java-validation) uses separate checkouts of the two revisions above.

## External software

* [HNFFS/NORENV](https://github.com/HNFFS/NORENV/tree/e4389c8924b69318f10a1d2e78ca03f37d839199) is a separate GPLv3 board environment ([license text](LICENSES/NORENV-GPL-3.0.txt)). The board overlay is the project benchmark, not a distribution of that BSP. The generated project is for local use. Treat combined firmware separately, including GPL obligations and component-specific terms, before any redistribution. Upstream components include [STM32CubeH7](https://github.com/STMicroelectronics/STM32CubeH7), [CMSIS](https://github.com/ARM-software/CMSIS_5) and [FreeRTOS](https://github.com/FreeRTOS/FreeRTOS-Kernel). Keil MDK/ArmCC is user supplied.
* Java comparison dependencies: [dsiutils](https://github.com/vigna/dsiutils) and [fastutil](https://github.com/vigna/fastutil). Plotting and processing: [NumPy](https://github.com/numpy/numpy), [Matplotlib](https://github.com/matplotlib/matplotlib), [lxml](https://github.com/lxml/lxml), [LibreOffice](https://github.com/LibreOffice/core). These are not redistributed. The editable schematics contain slide shapes; no fonts are bundled.
* The 23 input series are not redistributed. See [the input guide](README.md#dataset-sources) for source locations. Obtain the data under their respective terms.
