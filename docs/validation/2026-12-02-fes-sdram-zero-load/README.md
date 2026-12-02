# fes_sdram: the DE10 SDRAM addon declared at 0 pF, 2 December 2026

Tracker: [#2451](https://github.com/DeanoC/fes/issues/2451). Follows
[slice 4](../2026-12-02-fes-sdram-nextpnr-read-window/README.md), where
nextpnr gates read hold only and reports read setup ungated (−0.709 ns),
because the registered-pad profile used the 30 pF late bound at every
declared load (DeanoC/nextpnr#339 item 4).

## Declaration

Deano, 2 December 2026: "Declare the addon at 0 pF like Quartus." The
Quartus check build puts no `BOARD_MODEL_FAR_C` on any tester pin, so it
times the unloaded pin. The nextpnr declaration follows it. Like the declared
flights, this is a declaration, not a measurement: a zero-load reference
cannot bound a real board's output delay (the fork's gpio-timing README says
the same).

## Fork change

The registered-pad profile's late bounds become load-selected (nextpnr
branch `fix/issue-339-zero-load-late-bounds`, on DeanoC/nextpnr#342). At a
declared 0 pF they come from the 0 pF slow-corner maxima, rounded up to
10 ps; at any other load in (0, 30] pF, from the 30 pF ones, as before:

| Arc | 0 pF maximum | 0 pF bound | 30 pF bound |
|---|---|---|---|
| AD20 forwarder, rising launch | 4170 ps | 4170 ps | 5400 ps |
| AD20 forwarder, falling launch | 4151 ps | 4160 ps | 5380 ps |
| Registered data | 4143 ps | 4150 ps | 5280 ps |
| Registered OE | 4235 ps | 4240 ps | 5420 ps |

Early bounds are unchanged. The forwarder's 0 pF maxima come from
`ramtest-pad-reference0.json` (varying data, 12 observations) and a new
constant-forwarder fit at 0 pF, `clock-forward-reference0.json` (both
polarities, 16 observations, Quartus 17.0.2 under the lease). The two agree
exactly: late maxima 4170 / 4151 ps and early minima 2049 / 2045 ps.

The tester's forwarder launches on the falling edge (`DDR_HIGH=0`), so its
late bound drops from 5380 to 4160 ps, 1.22 ns.

## Gates (written before the replays)

Z1. **Fork bounds.** `IoDelayTest` checks each load's late bounds against
    that load's references (0 pF: `ramtest-pad-reference0.json` and
    `clock-forward-reference0.json`; 30 pF: as before), that a load as small
    as 1e-15 F takes the 30 pF bounds, and that a raised 0 pF maximum or the
    30 pF reference rejects the 0 pF bounds.
Z2. **30P is unchanged.** Replaying seal `9ac0f618` (`core.rbf` `bec534e0…`)
    through the slice 4 gate code at 30P with the fork build gives the seal's
    gate result: read hold +0.444 ns, read setup −0.709 ns, the same
    bitstream.
Z3. **0P read hold.** The same replay at 0P gives the same bitstream and
    read hold +0.444 ns (the early bound did not move).
Z4. **Can nextpnr gate read setup at 0P?** Only if, at the declared flights,
    its worst read setup is >= 0 **and** no more optimistic than Quartus's
    window on its own fit, +0.027 ns at slow 100C (the pad-capture record,
    B3). This is the criterion the per-corner check failed in
    DeanoC/nextpnr#341. If it fails, read setup stays reported and ungated,
    the Quartus check build keeps gating it, and the result goes to Deano.
    No allowance.

Expected before running: the 1.22 ns drop moves read setup from −0.709 to
about +0.51 ns, roughly 0.48 ns more optimistic than Quartus, so Z4 is
expected to fail. Known contributors from #341: Quartus subtracts 0.240 ns
of clock uncertainty, and nextpnr understates clock-network skew between
the IO edges.
