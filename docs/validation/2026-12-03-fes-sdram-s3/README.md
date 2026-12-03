# fes_sdram S3: the DE25 board SDRAM on the shared controller, 3 December 2026

Tracker: [#2451](https://github.com/DeanoC/fes/issues/2451), slice S3 of
[the plan](../../plans/shared-memory-controllers.md): "DE25 PHY wrapper, plus
a drop-in wrapper with `fes_de25_sdram`'s Avalon port built on `fes_sdram`;
managed DE25 tester moves to it; DE25 SDRAM sweep on Quartus Pro."

## Approach

Stage A swaps the controller like for like: the managed DE25 RAM tester's
`fes_de25_sdram` becomes `fes_sdram` behind a DE25 PHY and an Avalon wrapper
with the same ports, on the same clock and pin scheme. The machine clock
stays 52.222 MHz; the SDRAM clock pin stays the inverted machine clock; read
data is still captured on the machine clock's falling edge, at the chip edge
CAS + 0.5 clocks after the controller registers the READ; CAS latency 2.
Stage B, the rate sweep, changes clocks and is written separately before it
starts.

`fes_sdram_de10.v` and `parts.toml` remain unchanged. The shared
`fes_sdram.v` changes at `38c6342b` and is in the DE10 tester's source closure,
so the DE10 `fes.ramtest` consumer is affected. The separate
`boards/de25nano/ramtest/sdram.v` remains unchanged; the standalone diagnostic
and the DE25 Spectrum and C64 still build it until S4 and S6 move them.

### Speed grade (open question 1)

The locked rev. B resource package names the IS42/45VM16320G family but no
grade: it has no schematic or BOM, and no text file in it gives a full part
number. Until the chips on Kit D25 are read, the `de25-board` composite
binds: CL2 at 100 MHz and CL3 at 133 MHz at most. Rates above that are not
measurable on this evidence, not failed.

## Stage A gates (written before any code)

A1. **Drop-in.** The existing pin-model benches pass against the new
    wrapper with no change to what they check: `ramtest/sdram_tb.cpp`
    (initialization, both chips, byte masks, burst across the chip
    boundary, refresh during a paused write burst, reset) and every case of
    `ramtest_managed/sim.py`, including the three-clock standard shell with
    corruption and hold/drain. The old controller's bench keeps passing.
A2. **Timing-checking chips around the real PHY.** `make sim-fes-sdram`
    gains DE25-PHY cases at 52.222 MHz, CL2, with the chip models clocked by
    the forwarded clock; they pass with no timing violation, mismatch or lost
    request. A wrong PHY depth in the same harness must fail (negative
    control). The full tier passes.
A3. **DE10 shared consumer.** `fes_sdram.v` is also in the DE10
    `fes.ramtest` source closure. Run the shared-RTL simulation and the DE10
    RAM Tester build; run the `core:ramtest` kit check when the exact-head HIL
    plan requires it.
A4. **Quartus Pro 26.3.** The managed tester's registered producer builds
    from clean committed source under the Quartus lease and passes its
    existing timing, source-identity and package gates, with
    `ramtest-clocks.sdc` unchanged: the SDRAM window (output 2.0 / −1.0 ns,
    input 8.0 / 2.1 ns) and its endpoint-count guards.
A5. **Kit D25.** The package's bounded RAM-test capture (RUNNING, then two
    PASS frames for the 128 MiB board SDRAM) passes on J8G, and the kit is
    restored as `docs/de25-kit-hil.md` requires.

### Stage A results so far

| Gate | Verdict |
|---|---|
| A1. Drop-in | **pass.** `ramtest/sim.py --case sdram` runs the same `sdram_tb.cpp` checks against `fes_de25_sdram` and `fes_sdram_de25_avalon`; both pass. `ramtest_managed/sim.py` passes all six cases (scan, high-address, hold, hold-scan, video, and the standard shell with pin-model scan, corruption and hold/drain). Negative control, not committed: the wrapper with the PHY's read depth one clock late fails the same bench ("address/chip readback failed"). |
| A2. Chips around the real PHY | **pass.** `scripts/sim_fes_sdram.py` full tier: 72 cases pass, including `de25-phy-52.2mhz-{open,close}-bl{1,4}` with no violation or mismatch, and `checker-de25-phy-depth` (the PHY told it takes read data a clock late) failing with 14,075 mismatches as required. Smoke tier: 18 cases pass. |
| A3. DE10 shared consumer | **affected.** `38c6342b` changes `fes_sdram.v` in the DE10 `fes.ramtest` source closure. Offline results and the exact-head planner disposition are recorded below. The DE10 Quartus `fes.ramtest` build is **PENDING**. The planner requires `core:ramtest` HIL on Kit A or B; that exact-head check is **PENDING**. |
| A4. Quartus Pro 26.3 | **STALE for `38c6342b`.** The predecessor fit at `14ea9f56` produced package `4086f72141777ea5d7d05835fe7948a1bb7980dfaa07447c86020f14b456448b` and RBF `2a24cef3db57c4ac6f295304c3d02adb52c0fbcfadea71e96934110d66429aa1` (`a4/`). It recorded seed 1, machine clock setup +2.092 ns (slow 100C), hold +0.007 ns (fast 0C), and SDRAM pin setup +5.346 ns / hold +5.968 ns against `DRAM_CLK`. This head changes shared `fes_sdram.v`, a DE25 package input, so those fit, timing, RBF and package-seal results do not cover this head. An exact-head Quartus Pro 26.3 fit, timing/signoff checks, source identity checks and package seal are **PENDING**. |
| A5. Kit D25 | **STALE for `38c6342b`.** The recorded J8G run used predecessor package `4086f721…` (file sha256 `5e53a6cabddccacb9942a21a75242ce728d042140c757b5bac91e04f60b65259`) built at `14ea9f56`; its install, RAM test, stop, restore and MENU results are historical predecessor evidence only. The exact-head sealed package must pass J8G `core:de25-ramtest` HIL and restore verification; this is **PENDING**. |

### Offline checks and current HIL plan

The following checks ran against exact source head `38c6342bfe2479c1318d390a777aacc0a612fcfa`:

| Check | Command | Result |
|---|---|---|
| DE10 SDRAM timing/source consistency | `python3 -m unittest discover -s tests -p test_fes_sdram_de10.py -v` (from `sources/misteross/`) | **pass**, 4 tests. |
| Shared SDRAM simulation, full tier | `make -C sources/misteross sim-fes-sdram` | **pass**, 72 cases; DE10 PHY corners passed with no violations or mismatches. |
| Integrated DE10 RAM Tester simulation and Verilator lint/build | `make -C sources/misteross sim-fes-ramtest` | **fail before simulation** at 50 MHz Verilator build: `%Warning-SYNCASYNCNET` reports `reset` used asynchronously in `cores/fes-common/rtl/sdram/fes_sdram.v:340` and synchronously in `cores/fes-ramtest/sim/byte_bench.v:47`. No integrated DE10 bench result was produced. RTL was not changed to suppress this finding. |

The exact-head plan was run with
`python3 scripts/hil_plan.py classify --repo . --base-image-commit 632775aee1ca99d3ae9726f6aa79dee5a50b26ae --head 38c6342bfe2479c1318d390a777aacc0a612fcfa --json`.
It returns `OVERLAY core:de25-ramtest core:ramtest` and kit targets `A`, `B`
and `D25`. Thus `core:ramtest` HIL on Kit A or B is required, as is the J8G
`core:de25-ramtest` check; both exact-head hardware checks remain **PENDING**.

Address order: the wrapper gives the controller `address[26:1]`, so bit 26
picks the chip and the controller's `{row, bank, column}` order follows (the
old controller used `{bank, row, column}`). The pin-model bench's address
walk covers both chips and the chip boundary.

The HIL planner now maps `fes_sdram_de25.v` and `fes_sdram_de25_avalon.v` to
`core:de25-ramtest`, and `fes_sdram.v` to both RAM testers. Before this, a
change to the DE25 PHY alone would have planned no kit run.
