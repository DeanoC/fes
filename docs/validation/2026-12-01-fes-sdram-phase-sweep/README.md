# fes_sdram: DE10 read-capture phase sweep on Kits A and B, 1 December 2026

Tracker: [#2451](https://github.com/DeanoC/fes/issues/2451). Slice 3 of
[the capture plan](../2026-11-30-fes-sdram-io-window/capture-plan.md);
Deano started it on 1 December 2026, after slice 1 (#2533) set the 100 MHz
read sample from timing: S = 14.167 ns after the chip edge that launches the
word, a 9.167 ns capture phase.

Diagnostic only. Nothing here changes the sealed tester: its RTL, QSFs and
producer are untouched, and its source closure must stay equal to main's.

## What it measures

The sample time S that reads correctly on each kit, at 100 MHz, at room
temperature, on Quartus builds. It answers whether the rule's S sits inside
what this silicon reads, and how wide that range is beside the rule's
all-corner window (S from 12.74 to 14.02 ns at zero flight; slice 1
declared 0.2 to 1.4 ns of round trip on top). It does not measure board
flight, corners other than this room, or the nextpnr seal.

The 120 to 167 MHz rates, which have no datasheet window under the rule, run
once each at the rule's S as diagnostics (Deano: "do they work though? is it
too conservative compared to what it actually achieves?"). 50 MHz runs once
too. None of these is gated.

## Method

- **Sweep points.** `build_fes_ramtest_quartus.py` with
  `RAMTEST_READ_SAMPLE_PS` set builds the 100 MHz tester at that S. It
  writes patched copies of `top.v` (the 100 MHz `RAM_READ_SAMPLE_PS` entry)
  and `ram_pll.v` (the 100 MHz capture phase, (2.5 clocks + S) modulo a
  clock) into the build's project directory; each anchor must match exactly
  once. S joins the build's BUILD_ID and output directory. The PHY derives
  the capture edge, the falling-edge stage and the read latency from S, so
  every point is a consistent design.
- **Grid.** S_k = 14167 + round(k × 10000 / 24) ps for k = −12 to +12: one
  PLL phase step (0.417 ns at the 300 MHz VCO) apart, a full clock in all.
  All 25 points are built first.
- **Kit order.** On each kit: k = 0, then outward one step at a time on
  each side until the first failing point on that side, at most |k| = 12;
  then k = 0 again. A side that reaches |k| = 12 without a failure is
  reported as having no edge inside the grid, and the grid is not extended.
- **Pass at a point.** Byte preflight PASS (0x80/0x80 cases) and the full
  scan of six patterns with `ERR 00000000`. HPS DDR ports are recorded, not
  part of the verdict.
- **Kit runs.** `ramtest_s2_trial.py` as in slice 1: core-only development
  load, kit claimed in its status file, baseline image and bundle verified
  after, kit released idle and lease-free.

## Gates (written before any build or kit run)

P1. **Sealed tester unchanged.** fes.ramtest's source-input closure and its
    P&R recipe digest are equal on `origin/main` and on this branch.
P2. **The patch is exact.** With S = 14167 the patched `top.v` and
    `ram_pll.v` equal the originals byte for byte (unit test), and a value
    whose anchor is missing or repeated is refused.
P3. **Each point is the design it claims.** A point is measurable only if
    its Quartus build passes the check build's own timing gate, its STA
    clock table shows the capture clock at the expected phase (to the
    nearest 0.417 ns step), and the kit's displayed SDRAM first-word latency
    equals 9 + PHY_READ_EXTRA clocks at that S (12 at k = 0). Otherwise the
    point is "not measurable", never a window edge, and the outward walk
    stops on that side with that reason.
P4. **No drift.** k = 0 passes first and last on each kit.
P5. **Margin at the rule's S.** k = −1 and k = +1 both pass on both kits:
    the chosen S is at least one step inside each kit's passing range.

P5 is about Quartus builds. The nextpnr seal shares the pads and the PLL
but not the clock routes to them, so its own margin is not established
here. Only the early edge is a chip edge: past the late edge the bus can
still hold the word (the tester's single-word reads leave it undriven), so
a late passing point does not establish tOH.

## Results

(to follow)
