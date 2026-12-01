# ZX81-family game corpus on Kit D25, 1 December 2026

This record covers Z5 and Z6 of the [ZX81-family game corpus](../../plans/zx81-game-corpus.md) on
Kit D25 (`de25-j8g`, serial `TRWU8J8G`) in two claims:

- `K2`, at main `ecd1d566`;
- `K3`, at main `80d394c2`, the acceptance claim.

On DE25, Z1–Z4 are deferred until the open-ROM fix for
[#2527](https://github.com/DeanoC/fes/issues/2527) merges. The plan's
[Z1–Z4 amendment](../../plans/zx81-game-corpus.md#amendment-1-december-2026-z1z4-deferred-on-de25)
says why.

**Result (K3).**

- **Z5 (TS1500, Quack!) passes in both runs.** Each run plays 11 minutes. The game starts again and
  again, scores a new hiscore, ends in GAME OVER and returns to its front end. A 20 s recording 300 s
  into play has no black frame.
- **Z6 (ZX80, Complex Maths… WITH DRAGONS!) passes in both runs.** Each run plays just over 5
  minutes and answers 18 sums. The board's response matches the answer every time. The first two
  sums and their responses are the same as EightyOne's.
- **Smoke and conformance** pass on all four ZX81-family packages.
- **No black frames.**
- **Restore** is verified.

So the DE25 ZX80 and TS1500 cells move to `kit-accepted`. The ZX81 and TS1000 cells stay `sealed`.

`K2` passed smoke, conformance and restore, and reached both objectives. Its Z5 cadence capture ran
before play, though, and its Z6 runs played about 60 s, under the plan's 5-minute minimum for a 1K
case. Codex pointed out both gaps on #2539. `K3` reran both cases to the plan, and `K2`'s corpus runs
are not counted.

## Packages

These are the four packages sealed at main `732fdf20` in `/data/de25-zx81-corpus/B`, the same bytes
as the first corpus claim, `K1`. `scripts/de25_seal_plan.py --select auto` selects only MENU against
`732fdf20`, both at `ecd1d566` and at `80d394c2`. So no ZX81-family design or toolchain identity
moved, and these are the exact-main packages.

Each package's RBF payload and BUILD_ID equal those of the package sealed at `ca42c480` in
[#2510](../2026-11-30-de25-zx81-family-hdmi-reseal/summary.md), whose signoff timing admitted it. Only
the manifest's source revision differs.

| Model | Package | `.fcore` SHA-256 | RBF SHA-256 | BUILD_ID |
| --- | --- | --- | --- | --- |
| `fes.zx80` | `b8c4ae18fb97c3e7…` | `62149db3c8e3f697372e04dbb7edb3f4e9af0bf72f3169b6d4d1f4717bc7ee9c` | `345364a5148c4c85…` | `dc0e82e31ccd85c779eacc8c309994ee` |
| `fes.ts1500` | `41d4cc6a785d0d61…` | `1518b65de76d4453ade8c8e82ced39134bfb865c31788221300a5f6bf6cdec6e` | `db5d50226ee8fb36…` | `9b5b3caf332d31eb68222fe4691b42c5` |
| `fes.zx81` | `6a90fe75a9887d8f…` | `e9c3408d66bc2bdc381750d42af2786fd1072cec1b7e2af6cb84e070b2e8ba7d` | `1eb140862cc3…` | `a91e4f357ea89aaf306eb99bc8c8b417` |
| `fes.ts1000` | `165a82867811bd84…` | `9e57c0e3f29ff4f8e597594e673c34b29b46049e3ce36987d979e92a6db218ee` | `cdd216877269…` | `eedd1a651a880c227f35498a163ac8c9` |

The board runs the FES open ROMs linked in these packages:

- ZX80: open ZX80 ROM, SHA-256 `6c890fe0…a172`.
- TS1500: open ZX81 ROM, SHA-256 `eab6a0f1…47ac`.

EightyOne runs the Sinclair ZX80 and Timex TS1500 ROMs, as the
[reference amendment](../../plans/zx81-game-corpus.md#amendment-1-december-2026-reference-rom) sets
out. Those ROMs are not committed and their hashes are not published.

Media, by SHA-256, from Deano's library:

- `quack.p`: `b0c397b8…1663`
- `cmwd-add.o`: `7dd45dab…657d`

## Claims

| Claim | Head | Kit D25 IN USE | Operator hold | FREE (baseline verified) | Counted |
| --- | --- | --- | --- | --- | --- |
| `K2` | `ecd1d566` | 12:04:41 EET | 12:20:12–14:01:15 | 14:01:51 | smoke, conformance, restore |
| `K3` | `80d394c2` | 14:23:28 | 14:39:40–15:21:41 | 15:22:18 | smoke, conformance, restore, Z5, Z6 |

Each claim ran main's `scripts/powerboat/hil-de25-core.sh` at its exact head. The script is the same
at both heads. The only change is the operator hold after every package's smoke and conformance
([`kit/hil-zx-corpus-k2.diff`](kit/hil-zx-corpus-k2.diff), made by
[`kit/make-runner.py`](kit/make-runner.py)), the same insertion `K1` used.

Each claim activated its exact-head kit software bundle, then reactivated the baseline bundle
`cbf46803…`. The image is `a1c51ac3…` in both, and each claim's boot ID is the same before and after.
The restore check verified the MENU on HDMI.

The receipts follow `K3`:

- [`smoke-receipt-zx80.json`](smoke-receipt-zx80.json) and
  [`smoke-receipt-ts1500.json`](smoke-receipt-ts1500.json);
- [`acceptance-receipt-zx80.json`](acceptance-receipt-zx80.json) and
  [`acceptance-receipt-ts1500.json`](acceptance-receipt-ts1500.json);
- every run's facts, for both claims, in [`kit-runs.json`](kit-runs.json).

## Z6: ZX80, Complex Maths… WITH DRAGONS! (Addition)

[`kit/z6manual_k3.py`](kit/z6manual_k3.py) runs each launch:

1. It creates a fresh library entry with the `.o` as its cassette, launches it, and sends `LOAD`
   (`W`) and `RUN`.
2. It reads each screen from a hold grab, point-sampled to 256×192 and decoded with the open ZX80
   character set.
3. It answers sums right and wrong in turn until 300 s after `RUN`. The 20 s cadence video records
   while the third sum is answered and the fourth appears.
4. It stops and relaunches. The relaunch cold-boots to the K cursor. Then it loads the tape again
   and sends `LIST`.

| Run | Play | Sums | Responses | First two sums and responses | Final score | Relaunch `LIST` |
| --- | --- | --- | --- | --- | --- | --- |
| K3 r1 | 306 s | 18 | RIGHT for each right answer, WRONG with the correct sum for each wrong one | (−20+5i)+(−12+16i) RIGHT; (−20+2i)+(8−3i) WRONG, `IT WAS (-12-1I)` | `SCORE=9` | ` 170 LET E=A+C` … |
| K3 r2 | 306 s | 18 | the same | the same | `SCORE=9` | the same |
| EightyOne r1, r2 | 75 s | 2 | | (−20+5i)+(−12+16i) RIGHT; (−20+2i)+(8−3i) WRONG | | |

The later sums vary within a run, and both kit runs show the same sequence. After both Stops the
session is idle. Every sum and its response is in `kit-runs.json`.

## Z5: TS1500, Quack!

[`kit/cases.py`](kit/cases.py) (`K1`'s case driver) runs each Z5 launch:

1. Fresh entry, live tape, `LOAD ""`.
2. A 20 s cadence video once the front end shows.
3. 665 s of closed-loop play from [`kit/quack5c_ctl.py`](kit/quack5c_ctl.py), with a 256×192
   snapshot every second. Every frame from 300 s to 320 s is recorded at the capture rate.
4. Stop, relaunch, `LOAD ""` again, Stop.

[`kit/kquack2.py`](kit/kquack2.py) turns the snapshots into game states.
[`kit/livecheck.py`](kit/livecheck.py) checks the in-play recording.

| Run | Play (s) | Games (TAP TO FLY) | GAME OVER | Returns to front end | New hiscores | In-play recording | Stop / relaunch |
| --- | --- | --- | --- | --- | --- | --- | --- |
| K3 r1 | 670 | 30 | 30 | 29 | 1 (at 24 s) | 599 frames, 30 fps, 0 black | idle; cold boot to K, reload to front end |
| K3 r2 | 670 | 30 | 30 | 29 | 1 (at 27 s) | 599 frames, 30 fps, 0 black | idle; cold boot to K, reload to front end |
| EightyOne r1 | 691 | 24 | | 24 | 6 | | |
| EightyOne r2 | 691 | 22 | | 22 | 6 | | |

The plan's notes for Z5 say a game ends at the first collision, so "lose a life" and "game over" are
one event. A new hiscore on the TAP TO FLY screen means a game scored. Both runs reach the whole
objective: start a game, score, game over, and back to the front end. The last game of each run
ends inside the 665 s window, so the counts of games and returns differ by one.

Each 20 s in-play window covers one full game cycle: front end, TAP TO FLY, flight and GAME OVER.
Quack!'s flights are short, about 2 s with this controller. 44% of each run's snapshots show the game's
own front end, which it returns to after every GAME OVER, as in the reference.

### Changes to the kit-side tools

`K1`'s Z5 runs failed only on the capture side. These changes are tooling only; the packages, the
media and the objective are as frozen:

- **Capture.** `K1`'s calibration produced a wrong crop (`[1935, 0, -8, 0]`), and its frame reader
  averaged pixels (`flags=area`). The picture is an exact 3× scale in the 1080p capture. `K1`'s own
  calibration grabs measure it at x 577, y 214 (NTSC) and y 285 (PAL).
  - [`kit/k2-seed.py`](kit/k2-seed.py) sets those crops.
  - [`kit/zxlive.py`](kit/zxlive.py) now samples nearest-neighbour, which lands on each 3×3 block's
    centre.
  - Z6 already used the same point sampling in `K1`.
- **Controller.** EightyOne's controller (`kit/quack_ctl.py`) assumes its 50 fps display and
  xdotool keys. On the kit, keys go through the session input API and the capture runs at 30 fps.
  Probes in `K2` ([`kit/flaptest_ctl.py`](kit/flaptest_ctl.py)) showed:
  - the front end needs separate taps, about 1.5 s apart;
  - a tap every 0.2 s climbs and a tap every 0.4 s sinks;
  - the 120-frame "still" timer is 2.4 s in EightyOne but 4 s on the kit, which silenced the
    controller on TAP TO FLY.
  
  [`kit/quack5c_ctl.py`](kit/quack5c_ctl.py) is a bang-bang controller built from those findings:
  - it taps every 1.5 s on the front end;
  - it launches from TAP TO FLY with one tap;
  - in flight, it taps when the duck is below the pipe gap's middle, at most every 0.2 s;
  - after a death it waits 14 s, so the game returns to its front end, as the reference
    controller did.
- **State reading.** `zxstate.py` finds the front end by its ink count, more than 1900 sampled dark
  pixels. That count reads about 1450 on the board, because the open ROM's grey graphic characters
  are not Sinclair's. [`kit/kquack2.py`](kit/kquack2.py) matches pixel signatures from three
  reference kit snapshots instead:
  - the front end's bottom text row;
  - the TAP TO FLY box;
  - the GAME OVER box.
  
  It reads the hiscore on TAP TO FLY screens, which have no pipes. The reference snapshots are game
  frames, so they stay with the evidence on Powerboat (`K2-a2/analysis/refs`) and are not committed.

Five Z5 attempts in `K2` ended before the objective because of the controller. They are listed in
`kit-runs.json` (`invalid_attempts`) and none is counted.

## Black frames (#2453)

A frame is black when its peak luma is 7 or less. Every capture frame in `K2` and `K3` peaks at 255,
so the ≤ 40 limited-range rule of #2510 gives the same counts.

| Claim | Source | Frames | Black |
| --- | --- | --- | --- |
| `K3` | Smoke, conformance and hold stills | 208 | 0 |
| `K3` | Cadence videos `z5r1`, `z5r2`, `z6r1`, `z6r2` (20 s each) | 2400 | 0 |
| `K3` | Z5 in-play recordings, 300–320 s | 1198 | 0 |
| `K2` | Stills | 146 | 0 |
| `K2` | Cadence videos | 2400 | 0 |

## For Deano

Z5's play time includes Quack!'s front end, which takes 44% of each run as described above. The
plan says time "in its own name entry or menu doesn't count", which could be read to exclude it. The
EightyOne reference run has the same structure.

## Support matrix

- The DE25 `fes.zx80` and `fes.ts1500` cells move from `sealed` to `kit-accepted`. Each names the B
  package, this record's smoke receipt and its acceptance receipt.
- `fes.zx81` and `fes.ts1000` stay `sealed` until #2527's open-ROM fix merges, with a reseal and a
  Z1–Z4 run after it.
