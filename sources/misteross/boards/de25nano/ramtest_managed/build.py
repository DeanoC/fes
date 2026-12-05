#!/usr/bin/env python3
"""Integrate a bounded SDRAM test with the managed DE25 machine shell."""

QUARTUS_NEEDS_VENDOR = "de25"
from pathlib import Path
import importlib.util
import sys

HERE = Path(__file__).resolve().parent
BOARD = "sources/misteross/boards/de25nano/"
ROOT = "sources/misteross/"
COMMON = ROOT + "cores/fes-common/rtl/sdram/"
NAME = "RAM Tester"
DIRECTORY = "ramtest_managed"
CORE_ID = "fes.ramtest"
COMPONENT = "fes_de25_ramtest_standard"
SDC = BOARD + "ramtest/managed/ramtest-clocks.sdc"
MODELS = {"sdram": None}
ASSIGNMENTS = ()
LOCAL = ("fes_de25_ramtest_standard.v", "fes_de25_ramtest_standard_hw.tcl",
         "scan_control.v", "hold_guard.v", "status_video.v", "ramtest-clocks.sdc")
SOURCES = ({BOARD + "ramtest/managed/" + name for name in LOCAL} |
           {BOARD + "ramtest/scan.v"} |
           {COMMON + name for name in ("fes_sdram.v", "fes_sdram_de25.v", "fes_sdram_de25_avalon.v")} |
           {BOARD + "ramtest_managed/" + name for name in ("build.py", "model_clocks.py")} |
           {BOARD + "spectrum/derive.py",
            ROOT + "cores/fes-ramtest/rtl/ram_font.v", ROOT + "cores/fes-common/rtl/fes_video_720p.v"})


def load(path, name):
    spec = importlib.util.spec_from_file_location(name, path)
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


board = load(HERE.parent / "machine/board.py", "de25_ramtest_machine_board")
CLOCKS = load(HERE / "model_clocks.py", "de25_ramtest_model_clocks")


def selected(model):
    model = model or next(iter(MODELS))
    if model not in MODELS or model not in CLOCKS.MODEL_CLOCKS:
        raise ValueError("RAM Tester has no model " + str(model))
    return model


def model_clock(model=None):
    """One model's machine clock, as machine/board.py's clocks() and the parent check take it:
    its rate, PLL IP and parameters, SDRAM clocks, the board top's PLL comment and the reviewed
    parent digest (model_clocks.py)."""
    model = selected(model)
    entry = CLOCKS.MODEL_CLOCKS[model]
    return {"model": model, "hz": entry["hz"], "mhz": entry["mhz"],
            "pll_ip": BOARD + "ramtest_managed/" + entry["pll_ip"],
            "pll_parameters": {"gui_number_of_clocks": "2", "gui_output_clock_frequency0": entry["mhz"],
                               "gui_output_clock_frequency1": entry["audio_mhz"]},
            "sdram_clocks": (),
            # The shared clock's own words, so the board top is the shared PLL's.
            "pll_comment": board.SHARED_PLL_COMMENT,
            "parent_sha256": entry["parent_sha256"]}


def component_files(sources, model=None):
    selected(model)
    derive = board.module(sources, BOARD + "spectrum/derive.py", "ramtest_selected_transport")
    local = BOARD + "ramtest/managed/"
    files = {name: sources[local + name] for name in
             ("fes_de25_ramtest_standard.v", "fes_de25_ramtest_standard_hw.tcl")}
    for dest, source in {
        "fes_de25_managed_ram_scan.v": local + "scan_control.v",
        "fes_de25_ramtest_hold_guard.v": local + "hold_guard.v",
        "fes_de25_ramtest_video.v": local + "status_video.v",
        "fes_de25_ram_scan.v": BOARD + "ramtest/scan.v",
        "fes_sdram.v": COMMON + "fes_sdram.v",
        "fes_sdram_de25.v": COMMON + "fes_sdram_de25.v",
        "fes_sdram_de25_avalon.v": COMMON + "fes_sdram_de25_avalon.v",
        "ram_font.v": ROOT + "cores/fes-ramtest/rtl/ram_font.v",
        "fes_video_720p.v": ROOT + "cores/fes-common/rtl/fes_video_720p.v",
    }.items():
        files[dest] = sources[source]
    files["fes_de25_computer_transport.v"], record = derive.transport(
        sources[BOARD + "zx81-hps/fes_de25_computer.v"])
    return files, {"fes_de25_computer_transport.v": record}


def project_files(sources):
    return {}


def record_parameters(root, model=None):
    selected(model)
    return {"sdram_test_base": 0,
            "sdram_test_bytes": 128 * 1024 * 1024, "untested_banks": "hps-lpddr4,fpga-lpddr4"}


if __name__ == "__main__":
    board.main(sys.modules[__name__])
