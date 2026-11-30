# fes_sdram: DE10 SDRAM registers in the pads, capture from timing, 30 November 2026

Tracker: [#2451](https://github.com/DeanoC/fes/issues/2451). Slice 1 of
[the capture plan](../2026-11-30-fes-sdram-io-window/capture-plan.md);
Deano started it on 30 November 2026. Builds on #2515 (the pin-window
script and record), whose branch this one is cut from.

## Stage A: every SDRAM register in its pad

The RTL already has one plain register per DQ input, DQ output, DQ output
enable and DQM pin. Stage A only asks both flows to put them in the IO cells:
`FAST_INPUT_REGISTER`, `FAST_OUTPUT_REGISTER` and
`FAST_OUTPUT_ENABLE_REGISTER` on `SDRAM_DQ[*]`, and `FAST_OUTPUT_REGISTER`
on `SDRAM_DQML`/`DQMH`, in `cores/fes-ramtest/constraints.qsf` (nextpnr) and
`build_fes_ramtest_quartus.py` (Quartus). The fork's GPIO timing profile is
left for slice 4, where nextpnr first applies IO delays; it changes no
packing.

### Gates (written before any measurement)

A1. **nextpnr packing.** The producer's pad check covers all 38 SDRAM data
    and command pins: each DQ pin is one `MISTRAL_SDRIO` with `IOREG_IN`,
    `IOREG_OUT` and `IOREG_OE` set, its input register on the capture clock
    and its output and enable registers on the memory clock, and each of the
    22 command, address and mask pins is driven directly by a
    `MISTRAL_SDROUT`. A pack-only run of the producer's synthesis passes the
    check.
A2. **Quartus packing.** The check fit's report lists all 16 DQ pins with an
    input, output and output-enable register in the IO cell, and DQML/DQMH
    with an output register.
A3. **Sims.** `make sim-fes-sdram` and `make sim-fes-ramtest` pass.
A4. **Window, re-measured.** `ramtest_board_timing.py` on the stage A
    Quartus fit, reported per corner. This is the input to choosing the
    capture phase, not a pass/fail gate.

The capture-phase stage writes its own gates after Deano sets the declared
board round trip, before that build is measured.

### Stage A results

| Gate | Result |
| --- | --- |
| A1. nextpnr packing | **pass**: a pack-only run of the sealed `f85abf29` synthesis (`synth.json`, the netlist is unchanged by QSF) with this branch's QSF gives 16 `MISTRAL_SDRIO` with `IOREG_IN`, `IOREG_OUT` and `IOREG_OE` and 22 `MISTRAL_SDROUT`; `sdram_pad_register_evidence` accepts it (38 pads). Its unit tests cover each missing register, a shared or equal capture clock and a missing pad. |
| A2. Quartus packing | **pass**: the check fit's Bidir Pins table gives input, output and output-enable registers for all 16 DQ pins; DQML and DQMH have output registers. The fit meets its own timing gate (worst memory hold +0.118 ns). |
| A3. Sims | **pass**: `sim-fes-sdram` 67 cases; `sim-fes-ramtest` with both board-return negative controls. |
| A4. Window, re-measured | see below (`stage-a/window.json`) |

Tolerated flight with zero declared flight (C + R for the read, D − C for
the outputs), ns:

| Corner | Read | Write data | Write enable | Command | nCS |
| --- | --- | --- | --- | --- | --- |
| slow 100C | 4.034 to 7.260 | −3.569 to 2.091 | −3.691 to 1.995 | −3.132 to 2.214 | −3.418 to 3.296 |
| slow −40C | 4.288 to 7.691 | −3.611 to 2.044 | −3.755 to 1.969 | −3.194 to 2.185 | −3.495 to 3.284 |
| fast 100C | 5.557 to 9.771 | −3.851 to 2.717 | −3.895 to 2.671 | −3.612 to 2.767 | −3.781 to 3.284 |
| fast −40C | 5.982 to 10.179 | −3.848 to 2.717 | −3.899 to 2.697 | −3.652 to 2.773 | −3.800 to 3.267 |

With the write and mask registers in their pads, every output interface now
holds a D − C of −1 to +1 ns at every corner. The read is unchanged from the
pin-window record (its capture was already in the pad on Quartus): across all
four corners it tolerates a round trip of 5.982 to 7.260 ns at the current
capture, so the capture has to move about 6 ns earlier.
