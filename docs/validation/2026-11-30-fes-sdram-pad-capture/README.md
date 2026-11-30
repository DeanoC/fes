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
