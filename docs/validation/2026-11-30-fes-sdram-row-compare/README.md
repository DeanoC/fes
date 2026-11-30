# fes_sdram: take the open-row compare out of the decision, 30 November 2026

Tracker: [#2451](https://github.com/DeanoC/fes/issues/2451). Follow-up to
the decide/apply pipeline (#2503): with `OPEN_ROW=1` the controller missed
100 MHz on Cyclone V (Quartus 17.0.2 Fmax 82.9 to 86.7 MHz) because the row
lookup (`open_row[q0_bi] == q0_row`) sat inside the decision. Deano chose
this slice next (30 November 2026).

## The change

The decision keeps the one-bit open lookup `open_v[q0_bi]` and replaces the
row compare with a register, `q0_same`, that holds "the queue head's row is
its bank's open row". It is written:

- when q0 loads, from the incoming head (q1, or the client's request)
  against `open_row`;
- to 1 on an ACT's apply clock, which opens the head's own row.

It stays exact because `open_row` changes only on an ACT's apply clock, an
ACT is only ever issued for q0, and q0 never loads on that clock. Row hits
keep one column command per two clocks. `OPEN_ROW=0` does not use the
register and its logic is unchanged.

## Gates (written before any measurement of the change)

1. **Simulation.** `make -C sources/misteross sim-fes-sdram` passes every
   case. A negative control, a copy of the controller whose `q0_same` is not
   reloaded when q0 takes q1, must fail with a data mismatch, so the bench
   is shown to reach the stale-compare hazard.
2. **Throughput.** Every open-row case's `seq_read`, `seq_write` and
   `random_read` from `sim_fes_sdram` equal main's.
3. **Close-page unchanged.** The two close-page area configurations give the
   same LUT and FF counts as main, read from the same path.
4. **Area.** The committed band and `area_band.py` from
   [the pipeline record](../2026-11-29-fes-sdram-pipeline/area-method.md),
   unchanged. DE25 open-row BL1 is already over its ceiling (accepted by
   Deano on 30 November); a result over the ceiling is reported, not trimmed
   and not re-banded.
5. **Timing (Quartus only).** The S2 RAM tester with `OPEN_ROW=1` (a check
   build, not committed) on Quartus Lite 17.0.2 at 100 MHz, under the
   Quartus lease: non-negative setup and hold at all four corners. This says
   nothing about open-row on nextpnr.
6. **Consumer.** `fes_sdram.v` is in `fes.ramtest`'s source closure, so this
   change moves its `BUILD_ID`. Once #2504 is on main, `make
   build-fes-ramtest-100` reseals it: first-pass over its 8 seeds, passes if
   one seed meets every clock at signoff; if all 8 miss, that is a fail and
   is reported, not re-rolled. The sealed package then needs the byte
   preflight, the full scan with zero errors and HPS DDR ports 0-2 passing on
   Kits A and B.
