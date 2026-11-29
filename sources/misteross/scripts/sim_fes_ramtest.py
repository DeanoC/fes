# SPDX-License-Identifier: GPL-2.0-or-later
"""Simulate the RAM tester against the SDRAM addon and HPS DDR models."""

import os
import shutil
import subprocess
import sys
from pathlib import Path

if __package__ in (None, ''):
    sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
from scripts.verilator_waivers import lint_config

ROOT = Path(__file__).resolve().parents[1]
CORE = ROOT / "cores" / "fes-ramtest"
COMMON = ROOT / "cores" / "fes-common"
VERILATOR = os.environ.get("VERILATOR", "verilator")
# Every rate the tester builds (top.v's RAM_MHZ table).
RATES = (50, 100, 120, 133, 143, 167)


def pattern_counts() -> None:
    """The pattern table includes a mismatch on the final word."""
    output = ROOT / "build" / "fes-ramtest-pattern-count"
    output.mkdir(parents=True, exist_ok=True)
    sources = [
        CORE / "rtl" / "mem_channel.v",
        CORE / "rtl" / "pattern_latch.v",
        CORE / "sim" / "pattern_count_bench.v",
        CORE / "sim" / "pattern_count_tb.cpp",
    ]
    subprocess.run(
        [
            VERILATOR, *lint_config(VERILATOR), "--cc", "--exe", "--build", "--top-module", "pattern_count_bench",
            "-Wall", "-Wno-DECLFILENAME", "-Wno-PINCONNECTEMPTY",
            "-Wno-UNUSEDSIGNAL", "-Wno-UNUSEDPARAM", "-Wno-BLKSEQ",
            "-Mdir", str(output),
            "-o", "sim",
            *map(str, sources),
        ],
        check=True,
    )
    subprocess.run([str(output / "sim")], check=True)


def latency_stats() -> None:
    """Latency percentiles match a reference model of the histogram."""
    output = ROOT / "build" / "fes-ramtest-latency-stats"
    output.mkdir(parents=True, exist_ok=True)
    subprocess.run(
        [
            VERILATOR, *lint_config(VERILATOR), "--cc", "--exe", "--build", "--top-module", "lat_stats",
            "-GSAMPLES=16'd100",
            "-Wall", "-Wno-DECLFILENAME", "-Wno-PINCONNECTEMPTY",
            "-Wno-UNUSEDSIGNAL", "-Wno-UNUSEDPARAM", "-Wno-BLKSEQ",
            "-Mdir", str(output),
            "-o", "sim",
            str(CORE / "rtl" / "lat_stats.v"), str(CORE / "sim" / "lat_stats_tb.cpp"),
        ],
        check=True,
    )
    subprocess.run([str(output / "sim")], check=True)


def guard_regression() -> str:
    """Run the shared guard test with stable tool paths and no silent skip."""
    env = os.environ.copy()
    # The unittest runs from ROOT; preserve relative PATH entries across chdir.
    env["PATH"] = os.pathsep.join(str(Path(part or ".").resolve())
                                  for part in env.get("PATH", "").split(os.pathsep))
    configured = env.get("VERILATOR", "verilator")
    resolved = shutil.which(configured, path=env["PATH"])
    if not resolved:
        raise SystemExit(f"simulation requires executable: {configured}")
    for tool in ("make", "c++"):
        if not shutil.which(tool, path=env["PATH"]):
            raise SystemExit(f"simulation requires executable: {tool}")
    env["VERILATOR"] = str(Path(resolved).resolve())
    env["FES_HPS_DDR_GUARD_REQUIRED"] = "1"
    subprocess.run([sys.executable, "-m", "unittest", "-v", "tests.test_fes_hps_ddr_guard"],
                   cwd=ROOT, env=env, check=True)
    return env["VERILATOR"]


def main() -> None:
    if os.environ.get("FES_TOOLCHAIN_CACHE_ROOT"):
        raise SystemExit("simulation refuses a shared toolchain cache")
    global VERILATOR
    VERILATOR = guard_regression()
    pattern_counts()
    latency_stats()
    output = ROOT / "build" / "fes-ramtest-sim"
    output.mkdir(parents=True, exist_ok=True)
    controller = [COMMON / "rtl" / "sdram" / "fes_sdram.v",
                  COMMON / "rtl" / "sdram" / "fes_sdram_de10.v",
                  COMMON / "sim" / "sdram" / "fes_sdram_chip.v"]
    # fes_sdram's own waivers, for a Verilator that knows their rules.
    waivers = [COMMON / "sim" / "sdram" / "verilator.vlt"] if lint_config(VERILATOR) else []
    # The byte preflight through fes_sdram_de10 and a timing-checking chip at
    # every rate the tester builds.
    for mhz in RATES:
        byte_output = output / f"byte-{mhz}"
        byte_output.mkdir(exist_ok=True)
        subprocess.run([
            VERILATOR, *lint_config(VERILATOR), "--cc", "--exe", "--build", "--top-module", "byte_bench",
            "-Wall", "-Wno-DECLFILENAME", "-Wno-PINCONNECTEMPTY", "-Wno-UNUSEDSIGNAL",
            "-Wno-UNUSEDPARAM", "-Wno-BLKSEQ", f"+define+RAM_MHZ={mhz}", "-CFLAGS", f"-DRAM_MHZ={mhz}",
            "-Mdir", str(byte_output), "-o", "sim",
            *map(str, [*waivers, CORE / "rtl" / "sdram_byte_lane.v", *controller,
                       CORE / "sim" / "board_models.v", CORE / "sim" / "altiobuf_model.v",
                       CORE / "sim" / "byte_bench.v", CORE / "sim" / "byte_tb.cpp"]),
        ], check=True)
        subprocess.run([str(byte_output / "sim")], check=True)
    sources = [
        *waivers,
        CORE / "rtl" / "top.v",
        CORE / "rtl" / "mem_channel.v",
        CORE / "rtl" / "sdram_byte_lane.v",
        CORE / "rtl" / "pattern_latch.v",
        CORE / "rtl" / "ram_font.v",
        CORE / "rtl" / "ram_display.v",
        *controller,
        CORE / "rtl" / "ddr_channel.v",
        CORE / "rtl" / "ddr_rates.v",
        CORE / "rtl" / "lat_stats.v",
        CORE / "rtl" / "lat_monitor.v",
        COMMON / "rtl" / "fes_hps_ddr.v",
        COMMON / "rtl" / "fes_hps_ddr_guard.v",
        COMMON / "rtl" / "fes_application_gp.v",
        COMMON / "rtl" / "fes_video_720p.v",
        CORE / "sim" / "bench.v",
        CORE / "sim" / "board_models.v",
        CORE / "sim" / "altiobuf_model.v",
        CORE / "sim" / "hps_ddr_model.v",
        CORE / "sim" / "tb.cpp",
    ]
    # The shipped 100 MHz rate (CAS 2) with the DDR fault matrix, a CAS 3
    # rate, and the 100 MHz build with the controller told one PHY stage too
    # few or too many, which must fail. The bench clocks are ideal: this
    # checks the read depth, edge order and datasheet intervals, not physical
    # timing or the capture phase.
    wrapper = COMMON / "rtl" / "sdram" / "fes_sdram_de10.v"
    variants = (
        (output / "integrated-100", ("+define+RAM_MHZ=100",), "ddr-faults", None),
        (output / "integrated-143", ("+define+RAM_MHZ=143",), "pass", None),
        (output / "integrated-100-phy-short", ("+define+RAM_MHZ=100",), "negative", 1),
        (output / "integrated-100-phy-long", ("+define+RAM_MHZ=100",), "negative", 3),
    )
    for build, defines, mode, phy_depth in variants:
        build.mkdir(parents=True, exist_ok=True)
        build_sources = sources
        if phy_depth is not None:
            text = wrapper.read_text()
            if text.count(".PHY_READ_EXTRA(2)") != 1:
                raise RuntimeError("cannot construct the PHY-depth negative control")
            mutated = build / wrapper.name
            mutated.write_text(text.replace(".PHY_READ_EXTRA(2)", f".PHY_READ_EXTRA({phy_depth})"))
            build_sources = [mutated if source == wrapper else source for source in sources]
        test_env = os.environ.copy()
        test_env.pop("RAMTEST_DDR_FAULT_CASES", None)
        if mode == "ddr-faults":
            test_env["RAMTEST_DDR_FAULT_CASES"] = "1"
        subprocess.run(
            [
                VERILATOR, *lint_config(VERILATOR), "--cc", "--exe", "--build", "--top-module", "bench",
                "+define+SIM", *defines,
                "-Wall", "-Wno-DECLFILENAME", "-Wno-PINCONNECTEMPTY",
                "-Wno-UNUSEDSIGNAL", "-Wno-UNUSEDPARAM", "-Wno-BLKSEQ",
                f"-I{COMMON / 'generated'}",
                "-Mdir", str(build),
                "-o", "sim",
                *map(str, build_sources),
            ],
            check=True,
        )
        if mode == "negative":
            result = subprocess.run([str(build / "sim")], capture_output=True, text=True, env=test_env)
            if result.returncode == 0 or "RAMTEST_BYTE_PREFLIGHT_READ_MISMATCH" not in result.stderr:
                raise RuntimeError(f"capture-shift negative control did not fail as expected: {result.stderr}")
            print(f"PASS: a controller told PHY_READ_EXTRA={phy_depth} fails the byte preflight", flush=True)
        elif mode == "ddr-faults":
            result = subprocess.run([str(build / "sim")], capture_output=True, text=True, env=test_env)
            print(result.stdout, end="", flush=True)
            print(result.stderr, end="", file=sys.stderr, flush=True)
            result.check_returncode()
            if "PASS: twelve DDR latency fault and stop cases" not in result.stdout:
                raise RuntimeError("the 100 MHz simulation did not run the DDR fault cases")
        else:
            subprocess.run([str(build / "sim")], check=True, env=test_env)

if __name__ == "__main__":
    main()
