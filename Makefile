PYTHON ?= python3
DATA ?= build/raw
CPU ?= $(shell $(PYTHON) -c 'import os; print(min(os.sched_getaffinity(0)))')
export MPLBACKEND = Agg
export MPLCONFIGDIR = $(CURDIR)/build/mpl
export PYTHONDONTWRITEBYTECODE = 1
MEASURE = compress_measure
INPUT = build/input
PIN = taskset -c $(CPU) $(PYTHON)
.PHONY: report plots diagrams figures prepare pc analysis recovery widths rodata reproduce verify
.NOTPARALLEL:
report:
	$(PYTHON) report.py results
plots:
	$(PYTHON) figures/plot.py
diagrams:
	$(PYTHON) figures/diagrams.py
figures: plots diagrams
.PHONY: download
download:
	$(PYTHON) download.py "$(DATA)" $(if $(filter 1,$(WITH_ELF)),--with-elf)
prepare:
	@test -n "$(DATA)" || (echo 'Set DATA to the directory containing Elf/ and both PhysioNet CSVs'; exit 1)
	$(PYTHON) $(MEASURE)/prepare_main_inputs.py "$(DATA)"
pc:
	$(PIN) $(MEASURE)/review/run.py $(INPUT) build/pc
	$(PIN) $(MEASURE)/review/run.py $(INPUT) build/pc --conversion
analysis:
	mkdir -p build/analysis
	$(PYTHON) $(MEASURE)/review/pairs.py $(INPUT) build/analysis
	$(PYTHON) $(MEASURE)/review/reuse.py $(INPUT) build/analysis
	$(PYTHON) $(MEASURE)/stream_stats/paper.py $(INPUT) build/paper-results.tmp
	mv build/paper-results.tmp build/analysis/paper-results.json
	$(PYTHON) $(MEASURE)/stream_stats/converter_audit.py $(INPUT)
widths:
	$(PIN) -m $(MEASURE).parameter_ablation.run $(INPUT) build/analysis
recovery:
	mkdir -p build/recovery
	gcc -std=gnu11 -Os -DFDEC_FASTPOW -DFDEC_TEST_POWER_CUT -ffp-contract=off -iquote compress tests/fdec_recovery/aligned.c compress/fdec/fdec.c compress/utils.c -lm -o build/aligned
	gcc -std=gnu11 -O3 -fno-tree-vectorize -ffp-contract=off -DFDEC_FASTPOW -iquote compress $(MEASURE)/immediate_persistence/runner.c compress/fdec/fdec_decopt.c -lm -o build/do
	build/aligned $(INPUT)/*/*.bin > build/recovery/fdec.log
	build/do > build/recovery/do.log
	tail -1 build/recovery/fdec.log && cat build/recovery/do.log
rodata:
	$(PYTHON) tests/rodata.py
verify:
	$(PYTHON) tests/validate.py
	$(PYTHON) report.py build
reproduce: prepare pc analysis widths recovery rodata verify
