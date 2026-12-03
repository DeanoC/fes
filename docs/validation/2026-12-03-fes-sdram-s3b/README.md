# fes_sdram S3 Stage B: DE25 board-SDRAM rate sweep

Tracker [#2451](https://github.com/DeanoC/fes/issues/2451), slice S3, second
part. Stage A ([#2611](https://github.com/DeanoC/fes/pull/2611)) moved the
managed DE25 RAM tester onto `fes_sdram` through `fes_sdram_de25` at its
52.222 MHz machine clock, CAS 2. Stage B characterises that controller and PHY
at the plan's DE25 board-SDRAM rates on Quartus Pro 26.3
([plan](../../plans/shared-memory-controllers.md#speed-sweep-and-evidence)).

These gates were written and committed before any Stage B build or
measurement.

## Decisions (Deano, 3 December 2026)

- **Clock domain.** The whole tester runs at the SDRAM rate: each build sets
  the tester's machine clock to that rate, as DE25 PC/XT does at 100 MHz. No
  new clock crossing. A miss anywhere in the design is that rate's internal
  timing fail.
- **PLL scheme.** One build per rate with fixed IOPLL outputs. Run-time rate
  selection, and the choice between an IOPLL clock select and dynamic
  reconfiguration (plan open question 4), move to S5, where the tester steps
  through rates.

## Why the PHY changes

Stage A's PHY forwards the inverted machine clock and captures DQ on the
machine clock's falling edge. Its read path at 52.222 MHz, CAS 2, has
+2.092 ns of setup slack (A4 report, `DRAM_DQ[0]` to `phy|dq_sample[0]`, slow
100C) against a 19.148 ns period and the 8.0 ns CAS-2 access time: about
9.06 ns of the period goes to the clock's path out through its pad and the
word's path back in. That overhead does not shrink with the period, so the
falling-edge capture cannot pass much above 55 MHz at either CAS latency
(100 MHz CAS 3 projects to about −5 ns). Stage B gives `fes_sdram_de25` a
capture clock from the machine PLL at a phase chosen by the rule below, with
the read depth derived from that phase, as `fes_sdram_de10` does on the DE10
board and DE25 PC/XT does at 100 MHz. The SDRAM clock pin stays the inverted
machine clock. `fes_sdram.v` does not change.

Because the PHY changes, the shipped 52.222 MHz tester is rebuilt on it and is
one of the rows below.

## Speed grade

The fitted ISSI grade is still unknown (no BOM or marking in the locked
Terasic package; reading the chips needs a person). The `de25-board`
composite binds, the most demanding of the -5, -6 and -75 grades: CAS 2 needs
a clock of at least 10 ns, CAS 3 at least 7.5 ns.

## Datasheet read window

ISSI IS42/45VM16320G Rev. 0A, Table 11 (page 22), the document locked in
`parts.toml` (sha256 `ca58df0e…`):

| Grade | tAC CAS 3 | tAC CAS 2 | tOH |
| --- | --- | --- | --- |
| -5 | 4.5 ns | 6.5 ns | 2.1 ns |
| -6 | 5.5 ns | 8 ns | 2.5 ns |
| -75 | 6 ns | 8 ns | 2.5 ns |
| composite | 6 ns | 8 ns | 2.1 ns |

Each build's SDRAM input delays are the composite's for its CAS latency:
`-max` tAC, `-min` tOH. Output delays stay as Stage A has them (setup 2.0 ns,
hold 1.0 ns, the worst grade's). These figures are written here before any
Stage B timing result, and a build may not change them.

## Rows

| Row | Clock | CAS | Composite | Built |
| --- | --- | --- | --- | --- |
| R52 | 52.222 MHz | 2 | allowed | yes: the shipped tester, and the plan's "50" |
| R100c2 | 100 MHz | 2 | allowed (10 ns = tCK2 min) | yes |
| R100c3 | 100 MHz | 3 | allowed | yes |
| R133c3 | 133.333 MHz | 3 | allowed (7.5 ns = tCK3 min) | yes |
| R133c2 | 133.333 MHz | 2 | below tCK2 | no: not allowed by the part |
| R143, R167 | 143, 167 MHz | 3 | below the composite's tCK3 | no: not measurable until the fitted grade is known (-6 allows 166 MHz at CAS 3) |

A rate is not dropped, and a CAS latency is not swapped, after a row fails:
the failed row is recorded as it is.

## Capture phase rule

The capture clock's phase is chosen once per row by this rule, before that
row's production build:

1. One Quartus Pro check fit at the row's clock with the capture clock at a
   provisional phase reports, for every DQ pin, the word's latest arrival
   (slow corners, tAC) and earliest arrival (fast corners, tOH) at the capture
   register, relative to the machine clock.
2. The phase is the middle of the window those bound, snapped to the nearest
   phase on the IOPLL's grid. If the window is empty, the row fails the IO
   gate (B3) and no production build is made.
3. If the production build's setup or hold at the capture register is
   negative, the row fails B3. There is no second phase choice.

The provisional phase, the reported window, the chosen phase and the grid are
recorded per row in `rows.json`.

## Gates

Per built row:

- **B1. Simulation.** The pin-model bench (`boards/de25nano/ramtest/sim.py
  --case sdram`) and `scripts/sim_fes_sdram.py`'s DE25 PHY cases pass at the
  row's clock, CAS and derived read depth, and the PHY's checker case told it
  takes the word a clock late fails.
- **B2. Internal timing.** The production producer at the row's clock passes
  signoff with the existing rules and reviews, no `--timing-allow-fail`, and
  no unreviewed failed rule. A miss is recorded with its clock and path group,
  inside or outside the SDRAM logic.
- **B3. IO window.** In the same signoff, every SDRAM pin check passes
  against the composite figures above: outputs against `DRAM_CLK`, DQ inputs
  at the capture register.
- **B4. Kit D25.** A package the producer admits passes the bounded RAM-test
  capture on J8G (RUNNING, then two PASS frames for the 128 MiB board SDRAM),
  and the kit is restored as `docs/de25-kit-hil.md` requires. A row whose
  package the producer refuses is "kit: not run"; no allow-fail build goes on
  the kit.

For the change as a whole:

- **B5. Shipped tester.** R52 passes B1 to B4. The managed tester's default
  build stays R52 unless another row passes B1 to B4 and Deano chooses it.
- **B6. DE10 untouched.** `fes_sdram.v`, `fes_sdram_de10.v` and `parts.toml`'s
  existing fields do not change, and no changed file is in `build_fes_ramtest`'s
  source closure.

A rate becomes a selectable default only with B2, B3 and B4.

## Results

Not run yet.
