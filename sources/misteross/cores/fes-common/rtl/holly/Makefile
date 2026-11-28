VERILATOR ?= verilator
QUARTUS_ROOTDIR ?= /data/altera_pro/26.3/quartus
BUILD_DIR ?= ../../../../../../out/holly
BUILD := $(abspath $(BUILD_DIR))
TOP := fes_holly_tile
QUARTUS_JOBS := $(abspath ../../../../scripts/quartus_jobs.py)

.PHONY: test fit
test:
	mkdir -p "$(BUILD)"
	$(VERILATOR) --binary --timing --timescale 1ns/1ps --assert -Wall --top-module $(TOP)_tb \
		--Mdir "$(BUILD)/sim" $(TOP).sv $(TOP)_tb.sv
	"$(BUILD)/sim/V$(TOP)_tb"

fit:
	mkdir -p "$(BUILD)/fit"
	cp $(addprefix $(TOP).,sv qpf qsf sdc) "$(BUILD)/fit"
	cd "$(BUILD)/fit" && FES_QUARTUS_RUN_DIR="$(BUILD)/fit" \
		python3 "$(QUARTUS_JOBS)" run --edition pro --label agilex5-holly-tile --cap-minutes 20 -- \
		"$(QUARTUS_ROOTDIR)/bin/quartus_sh" --flow compile $(TOP)
