# #2578: shared-RTL consumer qualification for `fes.keyboard.events`

#2578 adds `fes.keyboard.events` to the shared `fes_computer_mailbox_core`
(`ENABLE_KEYBOARD_EVENTS`, default 0) in both copies of
`fes_computer_mailbox.v` (`cores/fes-common/rtl` and
`boards/de25nano/shared-rtl`) and fourteen lines to the generated
`cores/fes-common/generated/fes_computer.vh`. Those files are compiled by
other machines, so [Shared RTL under D12](../../../AGENTS.md#shared-rtl-under-d12)
applies. This record is the merge-to-main half of that rule: simulations and
synthesis of every consumer on the reviewed head. It contains no route, no
timing result, no seal and no HIL.

- **Head:** `18aad0d9cee13b01f106a6bf34d659efbd255968` (the Codex-reviewed head).
- **Base:** `841ffcf72148e892837869e4ebc9986da694e4f3`, the tip of #2565, on
  which this PR is stacked. It is not main; #2565's own delta from main is
  not measured here.
- **Hosts:** the CUDA build host (Yosys rows and ten DE25 rows) and Powerboat
  (DE25 Atari ST). Quartus Pro 26.3 under the Quartus lease on both.
- **Tools:** each producer's locked Yosys, authenticated from the CUDA slot of
  one toolchain cache, the same binary for both sides of a row.

## Scope

Consumers are the producers and board builds that read either changed file,
found with `git grep` for `fes_computer_mailbox` and `fes_computer.vh` over
`scripts/`, `cores/*/rtl` and `boards/de25nano`.

Not consumers, and not built here: Coleco, SG-1000, RISC-V, Menu and the DE10
RAM tester take only `fes_application.vh` from the generated directory; SMS
compiles `fes_computer_gp.v`, which includes `fes_simple_computer.vh`; Pong
takes neither. None of those files changed.

## Simulations

CI run [47072689921](https://github.com/DeanoC/fes/actions/runs/47072689921)
on the head passed every `fpga-simulation` job (29 jobs), among them the
shared block's `sim-fes-pcxt-mailbox` and the consumers' `sim-fes-apple2`,
`sim-fes-atari-st-smoke`, `sim-fes-c64-smoke`, `sim-fes-spectrum-smoke`,
`sim-fes-zx81-smoke`, the six `pcxt` jobs, `sim-fes-pc386`,
`sim-fes-pc386-scroll` and `sim-fes-de25-ramtest`, plus `fpga-producer`. The
whole run is green on its third attempt; the two earlier attempts failed only
in `parent-tests (media)`, a Bluetooth agent test outside this change.

## DE10: Yosys synthesis at base and head

Each producer's own Yosys program with `BUILD_ID` pinned to 32 zeros, one
pass per side, through `netlist_digest.py` (the #1694 record's tool with the
CUDA slot forced and four C64 models added):
`claude_kbevents_cond1.sh p1 <core...>`. Every row synthesized on both sides.

The raw netlists differ wherever a `src` attribute names a line of the edited
mailbox, so the comparison is `cell_counts.py`: a digest over cell-type
counts and the multiset of LUT masks, which does not depend on names.

| Cell | Cells base | Cells head | Digest base | Digest head | Verdict |
|---|---|---|---|---|---|
| `fes.apple2` | 7412 | 7412 | `487df56fa6c05ce4` | `487df56fa6c05ce4` | same logic |
| `fes.atari-st` | 29134 | 29134 | `9de880daaaeb8890` | `9de880daaaeb8890` | netlist byte-identical (`23d1fabf8e0da2a8`) |
| `fes.c64` | 27958 | 27958 | `c5fbbaba31cf4317` | `c5fbbaba31cf4317` | same logic |
| `fes.c64-ntsc` | 27972 | 27972 | `d014a1a4feaa89ab` | `d014a1a4feaa89ab` | same logic |
| `fes.c64c` | 29301 | 29301 | `4528e8f33321868e` | `4528e8f33321868e` | same logic |
| `fes.c64c-ntsc` | 29395 | 29395 | `6959d978cfaeab4c` | `6959d978cfaeab4c` | same logic |
| `fes.c64-pal-n` | 27973 | 27973 | `282515941482fb7e` | `282515941482fb7e` | same logic |
| `fes.c64-early-ntsc` | 27996 | 27996 | `0002f9c41c2aaf62` | `0002f9c41c2aaf62` | same logic |
| `fes.spectrum` | 14520 | 14520 | `9b03a6ca16bf4a13` | `9b03a6ca16bf4a13` | same logic |
| `fes.spectrum128` | 15851 | 15942 | `4d82189c56d753db` | `ee985886bb231120` | **moves** |
| `fes.spectrum-plus3` | 21204 | 21240 | `8a2724495506fd47` | `4e2864d039dbc79d` | **moves** |
| `fes.pentagon` | 18702 | 18702 | `9eea887646d43acb` | `9eea887646d43acb` | same logic |
| `fes.zx81` | 10930 | 10930 | `d2f3ae403b946084` | `d2f3ae403b946084` | same logic |
| `fes.zx80` | 10081 | 10081 | `cec4c3dafb825f8c` | `cec4c3dafb825f8c` | same logic |
| `fes.ts1000` | 10941 | 10941 | `e2155a8b7a9e538f` | `e2155a8b7a9e538f` | same logic |
| `fes.ts1500` | 11089 | 11089 | `491d5acbb1cf3788` | `491d5acbb1cf3788` | same logic |

"Same logic" means equal cell-type counts and LUT-mask multisets. It is not a
byte comparison and is weaker than one.

### Spectrum 128 and +3 move

Both machines keep their register, block-memory and multiplier counts
(5100 `MISTRAL_FF`, 193 + 32 M10K on the 128; 6659 and 225 + 32 on the +3)
and change only in LUT and carry mapping:

| Cell type | 128 base | 128 head | +3 base | +3 head |
|---|---|---|---|---|
| `MISTRAL_ALUT_ARITH` | 2532 | 2531 | 3325 | 3334 |
| `MISTRAL_ALUT2` | 829 | 860 | 1319 | 1368 |
| `MISTRAL_ALUT3` | 1456 | 1458 | 2097 | 2047 |
| `MISTRAL_ALUT4` | 1572 | 1606 | 2317 | 2272 |
| `MISTRAL_ALUT5` | 2780 | 2814 | 3380 | 3404 |
| `MISTRAL_ALUT6` | 1156 | 1147 | 1594 | 1643 |

Neither machine enables the new interface, and the 48K and Pentagon, which
compile the same top, do not move. The cause was not isolated: this was one
pass per side, so it does not show whether the mapping difference is stable.
The #1694 record measured the same kind of movement on these machines for a
default-off mailbox parameter and found it stable. Both count as touched:
their sealed packages are not reused, and each owes a reseal with its normal
timing and seal gates and exact-artifact HIL.

### PC/XT and pc386

- `fes.pcxt-dos`: the Quartus producer's Yosys elaboration through
  `pcxt_netlist.py`, both sides in one work path. `elaborated.v` is
  `fc67ef7a1399a73f` at base and `2cd2e60f5616c9b3` at head, 80 differing
  lines of 53567. With `src` attributes and Yosys's auto-numbered names
  normalized the two files are identical line for line. Quartus Lite
  synthesis of it was not run.
- `fes.pc386`: this PR changes the machine's own RTL, so there is no base
  comparison. `pc386_elaborate.py` ran the seal's Yosys elaboration of
  `pc386_system` at head: it elaborates, `pc386_system.v` sha256
  `a0a2f7fb1c1c52e2…`, Yosys `d273c1cb`, with the ROM `firmware.lock` pins
  (`abe6f29c…`). No Quartus synthesis, fit or seal was run.

## DE25: Quartus Pro synthesis at head

`build.py generate` for each machine from a clean checkout of the head, then
`quartus_syn golden_top` under the lease:
`claude_kbevents_de25_synth.sh <machine>:<model> ...` and
`claude_kbevents_de25_synth2.sh`. Atari ST ran on Powerboat through
`quartus_jobs.py remote --host powerboat --commit 18aad0d9c…`, run directory
`18aad0d9cee1-20261203T113416Z-claude-kbevents-DE25-atari-st-synthesis-42089e`.
Head only: there is no base-side build to compare.

| Configuration | Result | ALM estimate (of 46,800) |
|---|---|---|
| Spectrum 48 | synthesis successful, 0 errors | 9,585 (20 %) |
| Spectrum 128 | synthesis successful, 0 errors | 9,434 (20 %) |
| Spectrum +3 | synthesis successful, 0 errors | 11,625 (25 %) |
| Pentagon | synthesis successful, 0 errors | 9,511 (20 %) |
| C64 `pal` | synthesis successful, 0 errors | 12,441 (27 %) |
| Atari ST `520st` | synthesis successful, 0 errors | 13,715 (29 %) |
| PC/XT `xt` | synthesis successful, 0 errors | 10,334 (22 %) |
| pc386 `486sx` | synthesis successful, 0 errors | 39,743 (85 %) |
| pc386 `486dx` | synthesis successful, 0 errors | 45,241 (97 %) |
| ZX81 standard core | synthesis successful, 0 errors | 7,463 (16 %) |
| Managed RAM tester `sdram` | synthesis successful, 0 errors | 5,404 (12 %) |

The pc386 rows used the lock-pinned ROM hex copied into the checkout (this
host cannot build the firmware) and the CUDA Yosys slot.

## Not covered

- **DE25 C64 `nativepal`.** `c64/build.py generate --model nativepal` refuses
  ("native C64 requires the contained HPS shell composer"); the opt-in model
  builds only through `build_c64_package.py`, a full package build, which was
  not run.
- **pc386 `486dx` fit.** 97 % is a synthesis estimate with no base figure
  beside it; whether the design still fits was not tested.
- **Quartus synthesis of the DE10 Quartus-front-end cells** (`fes.pcxt-dos`,
  `fes.pc386`, the ZX81 family's registered Quartus Lite producer): only the
  Yosys rows above.
- **A second pass** of any DE10 row.
- **Physical qualification of every cell:** route, timing, seal and HIL.

## Physical qualification

The nightly store on the build host
(`~/.local/share/fes-qualification/store/state.json`) holds 33 cells at main
`809966c92`, which reads as the first baseline the rule asks for; under that
reading, shared consumer cells are pending nightly. Lander should confirm the
baseline before relying on it: if it does not count, those cells owe pre-merge
exact-head kit HIL instead. That shared-RTL deferral does not waive the
product-specific pc386 gates because this PR changes pc386's RTL:

- **DE10:** the Yosys elaboration above is not a product build. A Quartus Lite
  reseal with its normal timing and seal gates, followed by exact-head DE10
  HIL, remains outstanding.
- **DE25:** the synthesis rows are not final board fits. The required `486sx`
  and `486dx` product builds and board-fit/timing/seal results remain
  outstanding; in particular, the `486dx` 97% synthesis estimate does not
  establish that it fits. Exact-head Kit D25 HIL also remains outstanding.

This record therefore does not sign off `fes.pc386` on either board.
