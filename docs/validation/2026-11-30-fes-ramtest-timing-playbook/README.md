# fes.ramtest timing playbook, 100 MHz, 30 Nov 2026

The DE10 RAM tester (S2 of #2451) on the pipelined `fes_sdram` misses the
100 MHz memory clock on nextpnr bec82e36 (locked). The last real producer
build (tree cfb4e6347, synth.json `0b184f7f…`) failed all 8 seeds at the
production recipe (timing weight 10, critexp 2): best seed 7 at 99.30 MHz.
Deano chose the AGENTS.md timing playbook (30 Nov 2026) and allowed GPU time
past the 6 GPU-hour guideline.

Every route reuses that frozen synth.json and the producer's own nextpnr argv
(from its `qor-ranking.json`), changing only seed, weight, critexp and fork
flags (`playbook_route.py`). HIP on Powerboat, one exclusive `gpu-run` lease
per route, two at a time. Seeds are the production seed (2) plus the next two
in the recipe list (6, 1). A run passes only when every clock meets its
constraint (memory 100, pixel 74.25).

## Control

The harness replayed the producer's seed 7 at weight 10 / critexp 2 and wrote
the same `core.rbf` byte for byte (`1f153f52…`), at 99.30 MHz, so the rows
below are producer-equivalent routes of that netlist. `runs.jsonl` also holds
the producer's own eight production-recipe rows as stage 1, the GPU router
time and an upper bound on route time for every run.

## Stage 2: weight x critexp

| weight | critexp | seed 2 | seed 6 | seed 1 | closes |
|---|---|---|---|---|---|
| 10 (prod) | 2 (prod) | producer: all 8 seeds 94.77-99.30 | | | 0/8 |
| 300 | 2 | 94.70 | **101.78** | 95.55 | 1/3 |
| 1000 | 2 | 90.80 | 79.30 | **100.15** | 1/3 |
| 2000 | 2 | 92.29 | **100.24** | 96.86 | 1/3 |
| 10 | 5 | 97.53 | 96.29 | 87.07 | 0/3 |
| 300 | 5 | **102.69** | **104.21** | 98.26 | 2/3 |
| 1000 | 5 | 97.86 | **100.40** | **100.12** | 2/3 |
| 2000 | 5 | **104.64** | 93.01 | **100.77** | 2/3 |

Memory-clock MHz; bold rows meet every clock. Three pairs close on 2 of 3
seeds. Weight 300 / critexp 5 is taken forward: its miss is the nearest
(98.26) and both passes clear the ~2.4 MHz identity swing (#1926), where the
1000/5 passes clear by 0.1-0.4 MHz. The flag stage was not run: a candidate
needs no fork flag.

## Confirmation gate (written before the run)

The recipe change moves `BUILD_ID`, so the producer synthesises a new
netlist. The gate is the producer's own seal: `make build-fes-ramtest-100`
with the recipe at weight 300 / critexp 5, first-pass over its 8 seeds,
passes if one seed meets every clock at signoff. If all 8 miss, that is a
fail and is reported; the identity is not re-rolled and no other pair is
tried without Deano's OK.

## Confirmation result: pass

`make build-fes-ramtest-100` at tree 58230b846 (this recipe), BUILD_ID
`cbc881874244cea13b78ffe9bff41bc4`, new synth.json `7c7927f5…`. The seal's
first seed, 2, met every clock and the producer stopped there:

| clock | before (10 / 2, best of 8) | after (300 / 5, seed 2) | target |
|---|---|---|---|
| ram_clock.clocks[0] (memory) | 99.30 | 104.44 | 100.0 |
| display.pixel_clk | 76.37 | 79.66 | 74.25 |
| ram_clock.clocks[1] (capture) | 269.83 | 258.93 | 100.0 |

Package `f797be72ccd20fbbbe1292721085a6944ddba040e1371495fe3e2a02ec48cdf7`,
core.rbf `6e1b6604…`. This is one build identity; it is timing evidence for
this package, not a guarantee for every later identity. HIL on Kits A/B is
still owed before merge.

GPU: about 3.3 GPU-hours for this campaign (22 sweep routes, the control and
the producer), on top of about 7.3 earlier in S2.

## Kit A: FAIL (30 Nov 2026)

The exact package `f797be72…` (fcore `c95e7a61…`) loaded on Kit A as a
development core. HPS DDR ports 0-2 passed; the SDRAM byte preflight failed
on its first case ([frame](kitA-f797be72-byte-fail.png)): address 0, step 3,
BE 10, wrote `3CC7`, expected `3C5A`, read `3CC7`. The step-1 read of `A55A`
had matched only the last word written, so no read on that screen is shown to
have returned chip data: the mask, the read capture window or the chip not
responding all fit. The full-span scan did not start. The run was stopped and
Kit A was restored (same boot, baseline image and bundle, idle, lease free).

So weight 300 / critexp 5 is timing evidence only. The package is not
accepted, and the recipe must be re-confirmed by the producer after the PHY
fix.

## Kit A, 50 MHz diagnostic: PASS (30 Nov 2026)

One-variable check of the cause: the same tree (1966351c5) built by
Quartus Lite 17.0.2 at 50 MHz (`RAMTEST_MHZ=50`, timing gate passed),
package `ec44adc6…` (fcore `c671e21a…`), development load on Kit A. The
byte preflight passed all 128 cases / 512 reads and the full scan passed all
six patterns through halfword `03ffffff` with zero errors; HPS DDR ports 0-2
passed ([final frame](kitA-quartus50-pass.png)). Kit A was restored (same
boot, baseline image and bundle, idle, lease free).

So the write masks, chip select, init and the scheduler work on the chips.
The 100 MHz failure is the read capture window: S2's capture clock is at
+5000 ps, the chip clock's rising edge, which samples half a clock earlier
than main's kit-proven 100 MHz builds (controller rising edge) and lands at
the start of the data window at 100 MHz, where the tester reads the last
word written still held on the bus. At 50 MHz the same edge is well inside
the window.

The SDRAM read latency row reads `L 174 174 178 178` clocks at 50 MHz; that
figure is not yet explained and is checked before the fix is accepted.

## Re-confirmation gate after the capture fix (written before the run)

The capture fix (86a4201d8, merged as a92b256e7) adds a clock of read depth
at 100 MHz, so the netlist and BUILD_ID change. The gate is unchanged:
`make build-fes-ramtest-100` at weight 300 / critexp 5, first-pass over its
8 seeds, passes if one seed meets every clock at signoff. If all 8 miss,
that is a fail and is reported; the identity is not re-rolled and no other
pair is tried without Deano's OK. The sealed package then needs the full
scan on Kits A and B.

## Capture fix, Kit A at 100 MHz: PASS (30 Nov 2026)

Fix 86a4201d8 (merged a92b256e7): the PHY derives its read depth from a
15 ns board read return, which at 100 MHz is the earlier tester's proven
point, capture 4.5 clocks after the READ edge (+5000 ps, one more clock of
depth than the failing build). The RAM tester sims now model the board's
read return with a bus keeper; a core built for the failing round trip
fails exactly as Kit A did (step 3, expected `3c5a`, got `3cc7`).

Quartus Lite 17.0.2 at 100 MHz on that tree (package `003c569d…`, fcore
`a0472313…`): worst memory-clock setup +0.603 ns, hold +0.131 ns; capture
clock setup at least +2.978 ns over the four corners. On Kit A the byte
preflight passed 128 cases / 512 reads and the full scan passed all six
patterns through halfword `03ffffff` with zero errors; HPS DDR ports 0-2
passed ([final frame](kitA-quartus100-fix-pass.png)). SDRAM read latency
reads 12 clocks (first word, median) and 222 clocks for the last word of
the 16-read line, the line the latency monitor times; the 50 MHz figures
(9 and 174) are the same line at that rate. Kit A was restored.

This is a Quartus diagnostic of the fix, not the nextpnr package; the
producer re-confirmation follows under the gate above.
