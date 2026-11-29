# C64 PAL game acceptance on Kit D25, 29 November 2026

Part of [#2329](https://github.com/DeanoC/fes/issues/2329): the C64 (PAL)
tier-1 item, "matches the DE10 game corpus against the reference emulator".
This repeats the DE10 corpus in
[2026-11-07-c64-game-acceptance](../2026-11-07-c64-game-acceptance/summary.md)
on Kit D25 (`de25-j8g`, serial TRWU8J8G). It uses the same three titles, the
same input scripts (`inputs/kit-kik4.jsonl`, `kit-lode1.jsonl` and
`kit-mw3.jsonl`, byte-identical) and the same disks and firmware. The VICE 3.9
`x64sc` reference outcomes come from that record. NTSC and the C64C are out of
scope.

**What ran.**

- The sealed DE25 `fes.c64-pal` package
  `501f2339602b6cade903bd081c8d4ebd8fe64ec6b7684a3bf163cd250a920b39`
  (`.fcore` sha256 `d3349d8a133436ce55c5346ff94854fd71fe635747cc95923d67d73f426128de`).
  It was sealed with Quartus Pro 26.3 from main `e40c4173`, and is the same
  package as the conformance runs in #2431 and #2432.
- A private FogCast host built from main `e40c4173`.
- The kit software bundle built from main `e40c4173`,
  `d666ac09132659efd74537f9b4b22f165ce1cbf04cdbbadde68673a3c2463a6b`. J8G's
  baseline bundle rejects this package at admission, so every run installed and
  activated this bundle first. The running `mister-runtime`
  (`06bdd377…`) was checked against the bundle's manifest before any launch.
  Cleanup reactivated the baseline bundle `cbf46803…`.

The image and boot config were not touched.

Each case is two fresh library launches with a Stop between them, as on DE10.
Outcomes are semantic: screens reached, on-screen counters and course times,
and progress under input. The ROM, firmware and game disks are not in the repo
and their hashes are not recorded here. Each plan points at the same files as
the DE10 plan, and the driver checked each file's digest when it uploaded it.

## Result

| Case | Result | Notes |
| --- | --- | --- |
| 1 Kikstart: KERNAL load, both ports, split-screen, collisions, SID | **PASS** | Run `G3-kik4`, both launches. Course 1 times are P1 72.54 and P2 59.64, the same as both DE10 launches and VICE. Each held port moves only its own rider. The race completes back to the title. |
| 2 Lode Runner: Brøderbund loader, raw-sector level reads, joystick and keyboard | **PASS** | Run `G3-lode1`, both launches. Loader to the attract demo; fire starts LEVEL 001 with MEN 005; Ctrl+A gives MEN 004; Ctrl+U shows the level-end wipe, and the next grab shows LEVEL 002 with SCORE 0 and MEN 004; then sustained play, game over and restart. |
| 3 Metal Warrior 4: own drive code fastloader, live side-2 replacement, live eject | **PASS** | Run `G3-mw3`, both launches. Every scripted screen matches DE10 and VICE. The live replacement returned 200 with the same session and generation and the unit ready. The live eject returned 200 with the same session and generation and the unit empty. All play grabs are in the game. |

**Audio.**

- The audible content matches VICE in every case. Counting 1 s windows where
  the sound moves, Metal Warrior 4 is at 81.2 %, inside the 5-point tolerance
  the DE10 record declared against VICE's 82.2 %.
- Every recording is within 0.03 % of its wall time. That bounds the net
  drift; it doesn't by itself rule out single lost or repeated samples.
- The DE10 dropout rule does not transfer to this capture: it flags thousands
  of events in Metal Warrior 4 where DE10 had 0. They are the core's own output
  (pulse-wave plateaus and held waveforms), not transport loss. See
  [Audio](#audio), which also covers a core finding.

**Video cadence** can't be measured on Kit D25: its MS2109 capture runs at 30
fps. The 240 s cadence captures show 0 black frames in 7200 frames per launch.

**Kit.** J8G was claimed through its status file and both D25 locks for each
case. Each restore was checked by `scripts/de25_restore.py` (passed) and by
OCR of the HDMI menu, then logged `KIT D25 FREE (baseline verified)`. The runs
used a looser menu OCR test than the conformance runner's. Each run's saved
OCR (`restore-menu.txt`) shows the FES Home page ("FES Home Settings", the
Computers shelf) with no error overlay, and the wrapper now uses the runner's
test. Claim and release times:

- Kikstart: claimed 06:56:39, released 07:32:59.
- Lode Runner: claimed 07:32:59, released 08:03:41.
- Metal Warrior 4: claimed 08:03:41, released 08:35:56 (EET).

In every case the FogCast data paths and the SMMU fault counts on the kit were
unchanged.

## Case 1: Kikstart (run `G3-kik4`)

The path follows DE10 case 1:

1. `LOAD"*",8,1` through the native 1541.
2. `RUN`, then Space past the trainer.
3. `L` reads the high-score file, then `N`, `N`.
4. F1 F1 selects "two players, two joysticks", and F7 starts.

| | D25 r1 | D25 r2 | DE10 and VICE |
| --- | --- | --- | --- |
| Port 2 held 14 s | Player 2 at the Mr. Chip lorry; Player 1 still back at the brick wall | Same | Player 2 at the lorry; Player 1 coasts |
| Then port 1 held 8 s | Player 1 at the lorry; Player 2 ahead at the fence | Same | Same |
| Course 1: Player 1 / Player 2 | 72.54 / 59.64 | 72.54 / 59.64 | 72.54 / 59.64 |
| Race completes, back to the title | Yes | Yes | Yes |

The four 150 s blocks of seeded play follow. Each launch recorded about 1018 s
of audio.

## Case 2: Lode Runner (run `G3-lode1`)

As on DE10, the run's first launch is the superseded Kikstart port-isolation
script (the `iso-*` grabs). The two Lode Runner launches follow it.

| Check | D25 r1 | D25 r2 | DE10 and VICE |
| --- | --- | --- | --- |
| Load and attract demo | Attract running, SCORE 1875, LEVEL 001 | Same | Attract running, SCORE 2125 at their grab |
| Fire on port 2 starts level 1 | MEN 005, LEVEL 001 | Same | Same |
| Ctrl+A (abort) | MEN 004 | Same | Same |
| Ctrl+U (level advance) | Level-end wipe with MEN 004, LEVEL 001; first play grab LEVEL 002, SCORE 0, MEN 004 | Same | Same |
| Sustained play (600 s seeded) | Scores 150 to 500, men lost, game over, restart by fire | Scores up to 225, game over, restart | Same pattern |

- **Attract score.** The attract demo runs in real time from the end of the
  load. Both D25 launches show SCORE 1875 at the scripted grab. DE10 and VICE
  showed 2125 at theirs, one more 250-point gold, so their grab came a few
  seconds later in the same demo. The demo itself, and every later check, is
  the same.
- **Play grabs.** In r1, 18 of 19 show the play field and status line. One
  (`r1-p-011`) is a black screen between the game over (SCORE 250, MEN 001)
  and the next game; the grabs either side of it are in play. In r2, 18 of 19
  show the play field. One shows the game's high-score table
  between a game over and the restart.

## Case 3: Metal Warrior 4 (run `G3-mw3`)

| Check | D25 r1 | D25 r2 | DE10 and VICE |
| --- | --- | --- | --- |
| Config menu, then fastloader ON | Yes | Yes | Yes |
| Loading picture, then "PLEASE INSERT DISK SIDE 2 AND PRESS FIRE" | Yes | Yes | Yes |
| Live replacement (`session/live-media`) | 200, same session, generation 1 before and after, unit `ready` | 200, same session, generation 2, unit `ready` | DE10: same; VICE: monitor `attach` |
| Fire: side 2 loads through the game's drive code, then credits and the difficulty menu | Yes | Yes | Yes |
| EASY: "WHAT'S THIS ALL ABOUT?" | Yes | Yes | Yes |
| 240 s cadence capture, then 360 s of play under port 2 | The player walks and the screen scrolls through the yard and the building; "PIG SOUNDS - WHY?" and other dialogue | Same | Same |
| Live eject (`live-media/clear`) | 200, same session and generation, unit `empty` | Same | DE10: same |
| Stop | Idle | Idle | Idle |

All 11 play grabs in each launch are in the game.

## Audio

All six recordings are HDMI audio from the MS2109 capture, 48 kHz.
[tools/moving.py](tools/moving.py) and [tools/gapdetail.py](tools/gapdetail.py)
are new here. `aud.py`, `audiogap.py` and `cadence.py` are the DE10 record's
tools, unchanged.

| | Kikstart r1 / r2 | Lode Runner r1 / r2 | Metal Warrior 4 r1 / r2 |
| --- | --- | --- | --- |
| Recording, s | 1018.3 / 1017.8 | 758.2 / 758.7 | 911.7 / 910.7 |
| Samples against recorder wall time | −0.03 % / −0.03 % | −0.03 % / −0.03 % | −0.03 % / −0.02 % |
| Seconds where the sound moves (`moving.py`) | 900 / 901 | 115 / 111 | 740 / 741 |
| VICE, same metric as DE10 | 899/1015 | 124/756 | 751/914 (82.2 %) |
| `aud.py` active seconds (DE10 metric) | 900 / 902 | 741 / 633 | 911 / 910 |
| DE10 rule dropouts (`audiogap.py`) | 31 / 24 | 246 / 281 | 23002 / 21018 |

**Moving seconds.** `aud.py` removes one DC level for the whole file. On D25,
Lode Runner's output parks at about 50 different constant levels between
sounds: about 520 s per launch, from −5484 to +5544 LSB. `aud.py` counts every
parked second as active. `moving.py` removes each second's own mean instead.
By that measure:

- Kikstart and Lode Runner are within 13 windows of VICE.
- Metal Warrior 4 is at 81.2 % against VICE's 82.2 %, inside the 5-point
  tolerance declared in the DE10 record.

**The DE10 dropout rule.** The rule flags a run of at least 1 ms of identical
samples that cuts into a fast-moving signal. On DE10 it found 0 in Metal
Warrior 4. Here it finds thousands, so it doesn't measure transport loss on
this capture. The flagged runs have three sources.

- **Pulse plateaus.** In Metal Warrior 4, 95 % of the flagged runs start on a
  pulse-wave edge (a step of 1000 LSB or more) and sit exactly flat on the
  plateau. The core's digital SID gives an exactly flat pulse top while the
  envelope holds. The MS2109 passes PCM bit-exact (left equals right in every
  sample), so nothing smooths it. The DE10 record already noted this kind of
  exact hold in silence.
- **Held waveforms.** Kikstart's 11 title-music holds (about 32 ms each, one
  per bar) fall at the same game time in both launches, within 50 ms. That
  means the game produces them, not the capture. The same holds for Lode
  Runner's two holds in the scripted part. The rest of Lode Runner's (mostly
  16.7 ms, a tone frozen at one level and then a new note) happen during
  seeded random play, which differs between launches, so they can't be
  aligned.
- **No transport freezes.** The conformance `sid_tone` steps in the #2431 and
  #2432 runs hold a 440 Hz triangle for about 4 s each, and their captures
  have no flagged run. At Metal Warrior 4's rate of non-edge events (about
  1.3 per second), a transport fault would have shown about 10 there.

So nothing here shows audio loss on the D25 path, but this record doesn't
prove sample-level continuity against VICE either. It would need the core's PCM
compared with VICE's for the same input, not an HDMI capture.

**Core finding: DC is not removed.** The package's SID output has no output
high-pass, so DC is never removed. The reSID external filter that would do
that (`c64_sid_output_filter`) is only in the opt-in `RESID_FILTER` chain,
which the package leaves off. With a voice's envelope held and its waveform
gone, the output parks at a level that depends on the envelope and stays there
indefinitely.

A real C64 is AC-coupled, and VICE applies the external filter, so in both the
level decays. The parking is new since the DE10 record: DE10 Lode Runner
measured 120/764 active seconds with `aud.py`, where D25 measures 741/758.
Between the two seals, #2128 changed the 6581 oscillator path. The parked DC
is inaudible, but a jump between parked levels is a click, and the offset uses
headroom. This record doesn't fix it; it needs core work and a reseal.

## Harness notes

- **Bundle install.** The first six corpus attempts (`G-*` and `G2-*`) failed
  at admission before any game started, and each restored the kit:
  - the driver's ROM-less `/compatibility` probe, then the library entry, got
    `INVALID_ARCHIVE` from J8G's baseline kit software;
  - the conformance runner works because it installs the exact-head kit
    software first.

  The wrapper now does the same: install, activate, verify the runtime, and
  reactivate the baseline in cleanup. The driver no longer sends the probe;
  the launch is the admission, as in the D25 smoke.
- **Live media.** `live-media` is the same call the conformance `change-disk`
  uses. With side 2 of Metal Warrior 4 it continues the load. #2432 found that
  a swap to a disk with a different ID is not seen by the drive's DOS. The
  core holds the 1541 write-protect sense static (#775). The Metal Warrior 4
  sides didn't hit this.

## Files

- [kit-runs.json](kit-runs.json): the runs, the kit bindings, the restore
  evidence and the measured values.
- [tools/run-c64-de25.sh](tools/run-c64-de25.sh): the per-case claim, bundle,
  restore and release wrapper (Powerboat paths; a receipt, not a portable tool).
- [tools/c64run_de25.py](tools/c64run_de25.py): the driver.
- [tools/snapshot.py](tools/snapshot.py): the before/after kit snapshot for
  `scripts/de25_restore.py`.
- [tools/moving.py](tools/moving.py) and [tools/gapdetail.py](tools/gapdetail.py):
  the audio analysis above.

The evidence is on Powerboat under `/data/de25-c64-t1/corpus/runs/G3-*`.
