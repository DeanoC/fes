# fes_sdram: can nextpnr gate the DE10 SDRAM pin window? 2 December 2026

Tracker: [#2451](https://github.com/DeanoC/fes/issues/2451), slice 4 of
[the capture plan](../2026-11-30-fes-sdram-io-window/capture-plan.md):
"After slice 2, the producer applies the same input and output delays and
fails a seed that misses them." Slice 2 (DeanoC/nextpnr#339) landed as
DeanoC/nextpnr#340 at `4087c767`, a 1840 ps early bound on the AD20
`SDRAM_CLK` forwarder.

This is the feasibility check before any lock move or producer change:
whether the sealed package would pass that gate. **It would not.** Nothing
here changes a producer input; the slice stops here for Deano's decision.

## Method

`replay_window.py` replays the sealed fes.ramtest checkpoint (package
`6e0ba931`, `core.rbf` `afca463c`, routed with nextpnr `bec82e36`) with no
pack, place or route, once with the seal's own nextpnr and once with
`4087c767` (built against the tester's Mistral `8fcc4cb4` and Yosys
`d273c1cb`). It adds the fork's registered-pad profile
(`QUARTUS_17_0_2_RAMTEST`, 30 pF) to the forwarder and all 38 SDRAM pads
(16 `MISTRAL_SDRIO`, 22 `MISTRAL_SDROUT`), measures the forwarded clock at
its pad (probe run), and folds it into the Quartus check build's window
(`scripts/ramtest_board_timing.tcl`): tAC 6.0, tOH 2.5, tIS 1.5, tIH 0.8 ns;
each flight C, D, R 0.1 to 0.7 ns as declared in slice 1, and zero flight
for reference. CPU replays: diagnostic, not seal evidence.

## Results

Every endpoint is checked for setup and hold in both runs (16 reads, 34
write data and enable endpoints on 18 cells, 20 command endpoints).

| nextpnr | Clock at pad | Flight | Read setup | Read hold | Write setup | Write hold | Command setup | Command hold |
|---|---|---|---|---|---|---|---|---|
| `bec82e36` (seal) | 1.244 to 6.790 | zero | +0.691 | −1.596 | −2.178 | −1.376 | −2.029 | −1.489 |
| `bec82e36` (seal) | | declared | −0.709 | −1.396 | −2.778 | −1.975 | −2.629 | −2.088 |
| `4087c767` | 3.084 to 6.790 | zero | +0.691 | **+0.244** | −0.338 | −1.376 | −0.189 | −1.489 |
| `4087c767` | | declared | **−0.709** | **+0.444** | **−0.938** | **−1.975** | **−0.789** | **−2.088** |

(ns; worst over each group.) The `bec82e36` read figures reproduce the
slice 1 replay of `4087a26f` exactly.

- **#340 does what it was for:** read hold is now checkable and passes,
  +0.444 ns at the declared flights.
- **The full window fails.** At the declared flights, read setup misses by
  0.709 ns, write and command setup by up to 0.938 ns, and write and command
  hold by up to 2.088 ns. Quartus passes the same window at all four corners
  on its own fit (slice 1: worst read setup +0.027, read hold +0.051 ns).
- **Why.** nextpnr's pad model is an uncorrelated envelope. The forwarded
  clock spans 3.084 to 6.790 ns at the pad (fast-corner early bound, slow
  30 pF late bound). The data and command outputs keep a zero early bound
  (docs/mistral-io-delay.md: "Every supported load uses the conservative
  30pF late bound and a zero early bound"). Write and command hold set the
  latest clock against the earliest data, which no single corner does;
  setup sets the earliest clock against the latest data.
- **`4087c767` writes different bits for the same routed checkpoint** (the
  baseline replay's `core.rbf` differs from the seal's), so a lock move
  needs its own reseal and kit runs, whatever the gate.

## For Deano

The plan's slice 4 gate cannot pass on this model at the declared flights.
Choices, none taken:

1. **Fork work first.** Nonzero early bounds for the registered SDRAM output
   pads (as #340 did for the forwarder) would lift write and command hold;
   setup on all three groups needs corner-correlated clock and data bounds.
   Then slice 4 as planned.
2. **Gate nextpnr on read hold only**, the check #339 was filed for, and keep
   the full window on the Quartus check build. That is a narrower gate than
   the plan wrote, so it is your call.
3. **Park slice 4** with the window gated on Quartus only, as now.
