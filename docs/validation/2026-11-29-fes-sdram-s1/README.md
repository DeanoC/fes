# fes_sdram slice S1: simulation and area, 29 November 2026

Tracker: [#2451](https://github.com/DeanoC/fes/issues/2451), slice S1. Base
`539b2fd6d`. The shared controller is
[`sources/misteross/cores/fes-common/rtl/sdram/fes_sdram.v`](../../../sources/misteross/cores/fes-common/rtl/sdram/fes_sdram.v).
No core instantiates it, so no `BUILD_ID`, seal or kit artifact changes. HIL is
N/A.

## What this record establishes

**Established:** the controller's command sequences meet the datasheet
intervals of the part tables. This is checked in digital simulation at every
listed rate, against a cycle-level model that flags any violation. The cases
also show what the model and scoreboard catch.

**Not established:**

- FPGA timing closure at any rate;
- the external IO window (clock forwarding, flight time, capture phase);
- area after place and route;
- behaviour on a kit.

Slices S2 (DE10, nextpnr and Quartus Lite) and S3 (DE25, Quartus Pro) owe
those three kinds of evidence per rate.

## Datasheets

[`parts.toml`](../../../sources/misteross/cores/fes-common/rtl/sdram/parts.toml)
cites each document by SHA-256, and these hashes were checked:

| Document | SHA-256 | Source |
| --- | --- | --- |
| ISSI IS42/45VM16320G Rev. 0A | `ca58df0e…cbddf1` | Terasic DE25-Nano rev. B v1.0.0 package (the locked copy) |
| Etron EM63B165TS Rev. 2.4 | `1a913962…dbc7d2` | Manufacturer URL; matches the hash in the [PC/XT SDRAM envelope](../2026-11-18-pcxt-sdram-envelope/devices.json) |
| Alliance AS4C32M16SB Rev. 1.4 | `2cdfcb4b…6954f6` | Manufacturer URL; matches the same envelope record |

## Simulation

Command: `make -C sources/misteross sim-fes-sdram`. All 60 cases passed with
Verilator 5.032 (system) and 5.054 (toolchain cache).
[`summary-full.json`](summary-full.json) records every case, its parameters
and its results. The smoke tier (`sim-fes-sdram-smoke`, 13 cases) is the CI
pull-request target.

The measured MB/s figures are bus throughput in simulation, at the interface,
for 4096-request streams. BL1 is one halfword per request. The fastest
listed rate per part is CL3. The open-row policy uses the `{row, bank, column}`
map; close-page uses `{row, column, bank}`.

| Board, part table | Rate | Open-row seq. read | Open-row random read | Close-page seq. read | Close-page random read |
| --- | ---: | ---: | ---: | ---: | ---: |
| DE10 addon (`de10-addon` composite) | 50 MHz CL2 | 97.5 | 20.2 | 32.5 | 30.2 |
| | 100 MHz CL2 | 195.1 | 25.5 | 39.2 | 36.6 |
| | 133.3 MHz CL3 | 261.3 | 30.2 | 43.8 | 41.2 |
| | 142.9 MHz CL3 | 280.0 | 32.3 | 46.9 | 44.2 |
| DE10 addon (`etron-em63b165ts-6` only) | 166.7 MHz CL3 | 327.7 | 34.0 | 46.9 | 44.6 |
| DE25 board (`de25-board` composite) | 50 MHz CL2 | 97.5 | 20.3 | 32.6 | 30.2 |
| | 100 MHz CL2 | 194.9 | 25.4 | 39.2 | 36.6 |
| | 133.3 MHz CL3 | 260.9 | 30.2 | 43.8 | 41.2 |
| DE25 board (`issi-is42vm16320g-6` only) | 166.7 MHz CL3 | 326.8 | 33.9 | 46.8 | 44.5 |
| DE25 board (`issi-is42vm16320g-5` only) | 125 MHz CL2 | 244.9 | 28.4 | 41.0 | 38.6 |
| | 200 MHz CL3 | 390.7 | 31.5 | 43.7 | 41.4 |

Open-row sequential reads reach 97.4–98.3% of the bus peak (two bytes per clock). Random reads
mostly miss rows, so each pays a precharge and an activate. Close-page BL1 is
bound by the in-order queue head: each access waits for its own activate and
tRAS-safe auto-precharge. BL4 cases recover most of that loss; at 100 MHz,
close-page BL4 reads 196.2 MB/s sequentially and 147.2 MB/s at random. Clients
that want bandwidth should use open-row or bursts.

Every pass case refreshed within the 64 ms / 8192 average with at most 8 owed.
That includes a 12-interval idle stretch and saturated traffic.

The checker and fault cases each failed in the expected way:

| Case | Change | Caught as |
| --- | --- | --- |
| `checker-trcd`, `-trp`, `-tras`, `-trfc`, `-twr` | Controller given 1 ns for that interval | Timing violations |
| `checker-refi` | Controller refresh interval 40 µs | Refresh-rate violation |
| `checker-broadcast` | Broadcast refresh on the encoded chip-select pin | Chip 1 commands missing (violations) |
| `checker-phy-depth` | Controller told one PHY stage too few | Data mismatches |
| `fault-1` to `fault-5` | Chip 1: stuck bit 7, ignored top row bit, ignored DQM, ignored top column bit, lost bank-3 writes | Data mismatches |

## Bugs the bench found during development

1. **Back-to-back reads across chips.** One chip's output-release cycle
   overlapped the other's first beat. The controller now adds one clock when a
   read changes chip.
2. **Rate rounding.** The bench names rates by period, because 166.667 MHz
   rounds to 5999 ps, below the 6 ns minimum.
3. **Model too strict on write auto-precharge.** The model's start time used
   unrounded tWR. The datasheets state the chip uses tWR rounded up to whole
   clocks, so the model now does the same. The `checker-twr` case still fails
   a short tWR.

## Area

[`area.json`](area.json) records Cyclone V cell counts from `synth_intel_alm`.
The module was mapped alone, out of context, with Yosys `e240a4653` from the
toolchain cache, not the locked `d273c1cb`. These are mapped cells before
placement, not a fit.

| Configuration | LUTs | FFs |
| --- | ---: | ---: |
| DE10, two chips, open-row, BL1, 142.9 MHz | 673 | 375 |
| DE10, two chips, open-row, BL4 | 795 | 629 |
| DE10, two chips, close-page, BL1 | 536 | 271 |
| DE25, two chips, open-row, BL1, 133.3 MHz | 642 | 371 |
| One chip, close-page, BL1, 100 MHz | 375 | 237 |
| Existing `sdram_addon_port` (byte masks), for comparison | 183 | 150 |

The open-row tables (one row register per bank per chip) and the two-entry
request queue account for most of the difference from `sdram_addon_port`. The
queue is what allows one request per clock.

A first version had per-bank tRCD and precharge counters (874 LUTs, 431 FFs
for the first row above). They were replaced with shared counters, which wait
on the newest command to any bank and are therefore conservative.

The plan's one-sided area band needs a stable measurement. CI installs
Ubuntu's Yosys rather than the locked fork, so S1 records the figures and S2
enforces the band against the producer's own fit report.
