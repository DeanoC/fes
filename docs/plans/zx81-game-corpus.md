# ZX81 family game corpus (proposal)

Status: **proposal**, not yet run. Part of [#2329](https://github.com/DeanoC/fes/issues/2329)
(Machines → ZX81 family). The ZX81 family has no game corpus on any board.
DE10 doesn't have one either. A tier 1 cell needs "a precommitted game corpus
[that] passes against a reference emulator" ([forward plan](forward-plan.md),
quality tiers), so this page proposes the one both boards will share.

This page is the precommitted matrix: the cases, their media, their declared
objectives and the pass rule. It follows the Spectrum, C64 and Atari ST
acceptance records in `docs/validation/*-game-acceptance/`. As there, the
matrix is frozen before the first kit claim, and any change after a kit run
is posted as an amendment before the runs it covers. The results go in a dated
`docs/validation/<date>-zx81-game-acceptance/` record (`summary.md` and
`kit-runs.json`). This page is not rewritten with them.

## What the corpus must cover

| Model | Core ID | ROM on DE10 | ROM on DE25 | Internal RAM (DE25 package) | Video | Tape |
| --- | --- | --- | --- | --- | --- | --- |
| ZX81 | `fes.zx81` | user's Sinclair ZX81 ROM (`machine-rom`) | FES open ZX81 ROM, linked | 16 KiB | PAL | `.p` load and SAVE |
| TS1000 | `fes.ts1000` | user's TS1000 ROM | FES open ZX81 ROM, linked | 16 KiB | NTSC | `.p` load and SAVE |
| TS1500 | `fes.ts1500` | user's TS1500 ROM | FES open ZX81 ROM, linked | 16 KiB | NTSC | `.p` load and SAVE |
| ZX80 | `fes.zx80` | user's Sinclair ZX80 ROM (`zx80-rom`) | FES open ZX80 ROM, linked | 16 KiB | PAL | `.o` load only |

The DE25 packages carry the open ROMs in the bitstream
(`boards/de25nano/zx81/firmware.py`). The DE10 packages splice the user's ROM
at launch. So one title can pass on DE10 and fail on DE25 for a ROM reason
alone. The corpus therefore picks titles that stress the two things a ROM swap
can break:

- **Machine code that leans on the ROM.** Titles that use the ROM's display
  driver (the `$0281` and `$02BB` entry points), `KEYBOARD`/`DECODE`, `PRINT
  AT`, `CLS` and `FAST`/`SLOW`.
- **BASIC that the open ROM must run.** Titles that are partly or wholly
  BASIC, and saved programs with their system variables.

It also covers every model, both display rates, 1K and 16K images, and the
ZX80's `.o` path.

Out of scope, as in the tracker: Zon X sound and 16K RAM-pack carts, which wait
on the expansions ([#1568](https://github.com/DeanoC/fes/issues/1568),
[#1875](https://github.com/DeanoC/fes/issues/1875)). The baseline cell has no
sound hardware, so no case has an audio objective. Every case still checks
that the audio stream stays silent and never glitches the session. None of
these titles needs a joystick: the Bob's Stuff titles read a ZXpand joystick,
which the baseline cell does not have, so their keyboard controls are used.

## Media

All titles are author-provided free downloads in Deano's library on Powerboat
(`/mnt/emuhd/Games/ZX81`, `ZX80`, `Timex`), retrieved 24–25 October 2026 with
their source pages and `PROVENANCE.json`. A free download is not a grant to
redistribute, so nothing is committed: no media, no ROM, no frame. The run
record pins each media file by SHA-256, as the Spectrum and C64 records do.

Each run also binds the board and EightyOne to one ROM by digest:

- **DE25.** The open ROM is built from GPL source in this repository, so its
  SHA-256 goes in `kit-runs.json`. It is the `rom_sha256` the package's
  build writes to its `firmware.json` (`boards/de25nano/zx81/firmware.py`),
  and the image EightyOne loads must hash the same.
- **DE10.** The user's ROM is not committed and its hash is not published.
  The private evidence on Powerboat keeps the DE10 launch's ROM-link receipt
  digest and the digest of the file EightyOne loaded. `kit-runs.json`
  records only that the two were equal, and where that evidence is. A run
  where they differ is invalid.

| Title | Author | File | Size | RAM |
| --- | --- | --- | --- | --- |
| Boulder Logic | Bob's Stuff | `BoulderL.p` | 16 KiB | 16K |
| Miner Man | Bob's Stuff | `MinerMan.p` | 15.5 KiB | 16K |
| Shrooms | Bob's Stuff | `Shrooms.p` | 11.4 KiB | 16K |
| Virus | Bob's Stuff | `Virus.p` | 15.8 KiB | 16K |
| Quack! | Bob's Stuff | `quack.p` | 8.2 KiB | 16K |
| 1K Tetris | Adrian Pilko | `1K_Tetris.p` | 729 B | 1K |
| Slicer | Adrian Pilko | `slicer1k.p` | 840 B | 1K |
| Complex Maths… WITH DRAGONS! (Addition) | Jim Waterman | `…- 1K Addition.o` | 1K | 1K, ZX80 4K ROM |

## Matrix

Each case runs on both boards: DE10 on Kit A or B, DE25 on Kit D25. Each case
has two independent library launches per board. A launch is a fresh library
game, a tape load and the scripted path. Every 16K case plays for at least 10
minutes after the load. A 1K case plays for at least 5 minutes, since those
titles repeat on their own.

| Case | Model | Title | Controls | Declared objective |
| --- | --- | --- | --- | --- |
| Z1 | ZX81 | Boulder Logic | 5/6/7/8, 0, R | Load, front end, start level 1. Collect diamonds until the exit unlocks, lose a life to a falling boulder or a monster, and reach level 2. |
| Z2 | ZX81 | Miner Man | 5/6/7/8, P, R | Start level 1, collect a gem, pause and resume with P, restart the level with R. Clear level 1 so that level 2 shows its 4-digit level code. Enter that code at the front end and start level 2 directly from it. |
| Z3 | ZX81 | Shrooms | Z/X/K/M, L | Start a game, shoot centipede segments (score rises), lose a life, and reach game over and the front end. Redefine one key with R and play with it. |
| Z4 | TS1000 | 1K Tetris | O/P, Q/W | The game auto-starts. Move and rotate pieces both ways, clear at least one line, lose, and see the game restart. |
| Z5 | TS1500 | Quack! | keys from its front end | Start a game, score, lose a life, game over, back to the front end. |
| Z6 | TS1000 | Slicer | Z/M/N | Reach the bottom of the screen past the moving bars once, and die on a bar once. |
| Z7 | ZX80 | Complex Maths… WITH DRAGONS! (Addition) | keyboard, `RUN` | Load the `.o`, `RUN`, answer one sum correctly (real and imaginary parts) and one wrongly, and see the program's two different responses. Stop, relaunch and `LIST` the program after a reload. |
| Z8 | ZX81 | Virus | Z/X/K/M, L, P | Start a game, move, fire the pistol, pause and resume with P, lose a life, and reach game over. Stop, relaunch and reload the tape to the title again. |

Z1, Z2 and Z8 are the heavy machine-code titles. Z3 and Z5 add the ROM
`KEYBOARD`/`DECODE` path and key redefinition. Z4 and Z6 are 1K images under
NTSC timing. Z7 is the only ZX80 title the library holds. It's BASIC for the
original 4K ROM, so on DE25 it tests whether the open ZX80 ROM runs a third
party's program.

Every case also covers, with no separate objective:

- **Load.** The mounted tape loads through the core's trap (`$0347`, or
  `$0207` on the ZX80) to the title's first screen.
- **Stop and relaunch.** Stop leaves the session and agent idle. A relaunch
  cold-boots to the ROM's K cursor, and the same tape reloads.
- **Cadence.** A 20 s, 60 fps capture during play shows no black frames
  beyond the title's own blanking. `FAST` mode blanks the ZX81 display by
  design, and the reference shows the same blanking.

Persistence is not in the corpus. The ZX81 family declares cassette SAVE, and
conformance covers it (`config/de25-conformance.json`: SAVE, Stop, relaunch,
LOAD the saved tape, `LIST`). No corpus title saves to tape.

## Reference: EightyOne

The reference emulator is **EightyOne** (Windows; run under Wine on a host
that is not the kit). Each case runs in EightyOne with the same media and the
same ROM the board's package runs:

- for a **DE10** run, the user's Sinclair or Timex ROM, from the same private
  `~/roms` store HILQ uses;
- for a **DE25** run, the FES open ROM: `build_zx81_openrom.py --model zx81`
  (or `zx80`), the 8 or 4 KiB image the DE25 package links.

Comparing each board with the emulator on its own ROM keeps a ROM difference
apart from a machine difference. An open-ROM run that fails where the Sinclair
ROM run passes is an open ROM finding against `cores/fes-zx81/openrom*`, not a
core defect. It still blocks the DE25 cell.

EightyOne settings per model:

- ZX81 or ZX80 machine; TS1000 or TS1500 for the Timex models (NTSC);
- 16K RAM, and no RAM pack beyond it;
- no ZXpand and no sound device;
- real-speed tape off: instant load stands for the core's trap.

The run record pins the EightyOne version and the configuration file's
SHA-256.

**Feasibility gate (before the matrix freezes).** EightyOne has no headless or
scripted mode. The harness has to drive it under Wine on a virtual X display
(`Xvfb`) with synthesised key events, and grab frames from that display. Before
any kit claim, one title (Z4, the shortest) must show in the harness that it:

1. starts EightyOne with a fixed configuration and the tape on the command
   line, with no dialog;
2. plays a key pattern whose timing is logged;
3. dumps a 256×192 frame at given frame counts.

If that gate fails, this page is amended before any run, as a reference
change needs Deano's approval. The harness and its Wine prefix stay off the kit
host and off Powerboat's harness paths. It never runs a browser login (see
[AGENTS.md](../../AGENTS.md)).

## Comparison and pass rule

The ZX81 picture is 32×24 character cells of 8×8 pixels, black on white. Each
compared frame is reduced to that grid from the HDMI capture. A cell matches
when its 64 pixels match after thresholding. Inverse characters are kept apart
from normal ones. No brightness or "not black" check is used. Comparisons are
by game state, as in the other corpora:

- the screens reached (front end, level, game over);
- the on-screen counters: score, lives, level, Miner Man's level code;
- the outcome of each input in the scripted path, compared with the same
  pattern in EightyOne.

A static screen (front end, level start, Z7's prompts) must match EightyOne in
at least 95% of cells, with any mismatch explained (moving sprites, a counter
or a timer). A screen in play is judged by state, not by cell count.

A **case passes on a board** when both launches reach its declared objective,
each with its minimum play time after the load, and Stop and relaunch behave
as above. The play window is from the first game input to the end of play,
recorded per run in `kit-runs.json`. Time a title spends in its own name entry
or menu doesn't count. A launch that never got its media or package (a driver
or host failure) is invalid and is rerun, not counted. A case that reaches only
part of its objective is **inconclusive**, not a pass, until two runs show the
whole objective or an amendment changes it.

The **corpus passes for a cell** (model, board) when every case on that model
passes on that board. For DE25 this is the "matches the DE10 game corpus
against the reference emulator" condition of tier 1. Each cell needs:

- ZX81: Z1, Z2, Z3 and Z8;
- TS1000: Z4 and Z6;
- TS1500: Z5;
- ZX80: Z7.

The TS1500 and ZX80 have one title each, because the library holds only one
that fits. A second title for each is an open item before the matrix freezes.

## Kit path

Runs use the normal library flow through a private FogCast host, as in the
Spectrum and C64 records:

1. Import the exact package. On DE10, link the model's firmware.
2. Create a fresh library game, select the tape, launch.
3. Send keys through `/api/v1/session/input`.
4. Stop, then relaunch the same game.

Kit rules are those of [AGENTS.md](../../AGENTS.md) and
[`docs/de25-kit-hil.md`](../de25-kit-hil.md). Claim the kit in its status file
before a run, restore the baseline image and bundle afterwards, and log the
verified restore. Never substitute a DE10 kit for D25 or the other way round.

## Open items before the matrix freezes

- The DE25 ZX80, TS1000 and TS1500 packages: the DE25 producer builds only
  `fes.zx81` on main until [#2433](https://github.com/DeanoC/fes/pull/2433)
  lands, and each needs its Kit D25 smoke before its cases can run.
- The EightyOne feasibility gate above.
- A second TS1500 and a second ZX80 title, if the library gets one.
- Objective wording and keys for Z5 (Quack!) after reading its front end in
  EightyOne. The library copy has no inlay.
- Deano's approval of the matrix, posted on #2329 before the first kit claim.
