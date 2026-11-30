# fes_sdram: the DE10 SDRAM pin window on Quartus, 30 November 2026

Tracker: [#2451](https://github.com/DeanoC/fes/issues/2451). After S2
(#2504) the RAM tester's external SDRAM window was bounded only by kit
results: a capture 3.5 clocks after the READ failed on Kit A at 100 MHz and
4.5 clocks passed, which puts the board round trip between 7.5 and 14 ns
([S2 record](../2026-11-29-fes-sdram-s2/README.md#not-established)). Deano
chose this slice next (30 November 2026).

## What this can and cannot establish

- The read window at the chip is one clock minus tAC plus tOH: 10 − 6 + 2.5
  = 6.5 ns at 100 MHz. The kit bound on the round trip is also 6.5 ns wide,
  and it includes FPGA terms (the forwarded clock's path to its pad and the
  DQ input path) that STA models itself. Using it as an SDC board input
  would count those twice and leave no window, so it is not used.
- The registered producer is nextpnr. Its fork has IO-delay support and a
  fitted pad profile, but that profile covers registered pads, and on
  nextpnr this PHY's DQ capture registers stay in the fabric (S2 record).
  This slice therefore changes no producer input: the tester's BUILD_ID does
  not move, and nothing here is a statement about the sealed package's
  routes.
- What it does: a TimeQuest pass over the Quartus 17.0.2 check fit
  (`make build-fes-ramtest-quartus`, 100 MHz) with the chip's datasheet
  window as SDC constraints and the board flights as declared inputs. It
  reports, per corner, the flight each interface tolerates.

## Model

The SDRAM clock is an `altddio_out` that rises on the controller clock's
falling edge, declared as a generated clock on `SDRAM_CLK` inverted from the
memory PLL output, so its fitted path to the pad is clock latency and is not
added again. Chip numbers are the `de10-addon` composite (Etron EM63B165TS
and Alliance AS4C32M16SB, -6 and -7, Rev. 2.4 and Rev. 1.4 Table 16, the
locked PDFs in `parts.toml`): CL2 tAC 6 ns, tOH 2.5 ns, tIS 1.5 ns, tIH
0.8 ns. With clock flight C, outgoing flight D and returning flight R:

```
input  max = tAC + Cmax + Rmax      input  min = tOH + Cmin + Rmin
output max = tIS + Dmax - Cmin      output min = Dmin - Cmax - tIH
```

Read word binding: per Etron figure 20 a CL2 word is launched tAC after the
chip edge CAS − 1 after the one that samples the READ. The PHY's capture edge
comes from its own parameters (`fes_sdram_de10.v`: READ registered at edge
0, chip samples at 1.5, pad capture at `(CAS + 1 + READ_RETURN_PS / CLK_PS)`
clocks plus `CAPTURE_PS`), and the read paths get a setup multicycle equal
to the number of capture edges after the launch edge. For the tester at
100 MHz that is 2.

The second chip's select passes through an inverter on the module whose delay
is not known. nCS is timed as a direct pin and the inverter delay it leaves
room for is reported, not assumed.

## Gates (written before any measurement)

All on one Quartus 17.0.2 fit of `origin/main`, under the Quartus lease, at
all four corners.

1. **Coverage.** With the board constraints applied, no `SDRAM_*` port other
   than `SDRAM_CLK` is an unconstrained input or output, and every timed
   group has paths: read (16 DQ to the capture registers), write data, write
   enable, command/address (A, BA, CKE, nRAS, nCAS, nWE, DQML, DQMH) and nCS.
2. **The constraints bite.** Re-running with Rmax raised by the worst
   corner's zero-flight read setup slack plus 0.100 ns gives that corner's
   read setup slack −0.100 ns (±0.005). The same for Dmax on write-data
   setup.
3. **Word binding control.** Binding the read to one capture edge earlier,
   the 3.5-clock capture that failed on Kit A, gives at every corner a
   tolerated round trip (C + R) that excludes all of 0 to 2 ns.
4. **Window.** With flights declared as 0 to 1 ns each (an assumption for
   short addon traces, not a measurement), the kept binding meets read setup
   and hold, and write and command setup and hold, at all four corners. nCS
   is judged without the inverter, whose allowance is reported.

A gate that fails is reported as failed. No flight, margin or binding is
changed after the measurement to make one pass.
