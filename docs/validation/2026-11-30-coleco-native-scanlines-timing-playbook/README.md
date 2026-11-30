# Coleco native Scanlines timing playbook, 2026-11-30

This is a **diagnostic sweep on a retained historical shell**, not a production seal or hardware acceptance. The shell's source revision is `890e3f7452d0e225566a1b641bd5a01f9d07823a`; the observing producer was `af9d79f79b9d82ddd5d44f9a8c8acb04b43d7374`. A direct hash comparison found 18 of the shell's 81 recorded source inputs differ from the current candidate worktree (`7ca76151efba59c4b8e7a9b4682d7761478837d3`). The sweep does not establish a timing result for a newly built current-source shell.

The original native Scanlines route at weight 300, criticality exponent 2, seed 13 missed pixel timing at 71.551 MHz against 74.250 MHz. An exact replay on the same frozen inputs and authenticated binary produced the identical timing report, routed netlist and RBF hashes. The 35 subsequent routes completed with 31 timing passes and four timing misses; the exact replay is recorded separately. The minimum passing standard is 2 of 3 seeds, a **candidate** only. System clock was 53.990/52.225 MHz and audio clock 176.491/12.288 MHz in every recorded route; the table gives pixel achieved MHz against the recorded 74.250069 MHz constraint.

| Weight | Critexp | Fork flags | Seed 13 | Seed 14 | Seed 15 | Timing passes |
| ---: | ---: | --- | ---: | ---: | ---: | ---: |
| 300 | 2 | none | 71.551 | 76.394 | 76.552 | 2/3 |
| 300 | 5 | none | 78.217 | 76.687 | 75.284 | 3/3 |
| 1000 | 2 | none | 76.371 | 78.186 | 72.265 | 2/3 |
| 1000 | 5 | none | 75.267 | 78.358 | 74.979 | 3/3 |
| 2000 | 2 | none | 77.262 | 77.375 | 76.494 | 3/3 |
| 2000 | 5 | none | 70.532 | 71.078 | 75.347 | 1/3 |
| 300 | 5 | arrival-pin-assignment | 79.039 | 78.370 | 75.296 | 3/3 |
| 300 | 5 | isolated-lut-placement | 75.483 | 75.930 | 77.220 | 3/3 |
| 300 | 5 | arrival-pin-assignment + isolated-lut-placement | 75.341 | 75.781 | 78.076 | 3/3 |
| 1000 | 2 | arrival-pin-assignment | 75.821 | 77.724 | 74.096 | 2/3 |
| 1000 | 2 | isolated-lut-placement | 76.523 | 75.850 | 74.856 | 3/3 |
| 1000 | 2 | arrival-pin-assignment + isolated-lut-placement | 76.476 | 76.057 | 77.652 | 3/3 |

The proposed bounded candidate changes native Scanlines criticality exponent from 2 to 5 at weight 300 while retaining production seed 13 and leaving native Direct unchanged. Against this historical shell, that unflagged pair passed 3/3 seeds: 78.217, 76.687 and 75.284 MHz. This does not qualify the proposed source change. Build a fresh current-source native shell and the exact normal production Scanlines part; require its full timing, route, CRAM, seal and applicable kit HIL checks. Do not waive or loosen any constraint.

## Evidence and budget

`runs.jsonl` holds 37 rows: the original failed route, its exact replay and all 35 later routes. Each later route retains its original start and finish receipts without alteration, with route argv, normalized controlled environment, identities, frozen hashes, backend and physical grants, observed waits, all clock values and route elapsed time. Contention beyond observed phase-lease waits was not independently established. The original route argv and normalized environment are reconstructed from the matching authenticated recipe and exact replay; the original ambient lease configuration was not recorded. Replay and original report `<private-build-home>` because that is how the execution receipt normalized HOME. Other environment fields and raw receipts were not redacted or changed.

The raw per-route logs and original artifacts remain in the private worktree recorded by their absolute `route_log_path` and SHA-256 in each row. The original campaign JSONL SHA-256 is `c8d4db9222e077cf74ad8328e4e6f7a506da2d70f44fc92e110e4ecd91b1bc02`. These paths are retained evidence locations, not portable source files; preserve that worktree until the evidence is deliberately archived. No raw campaign records or logs were modified by this summary.

The campaign conservatively charged 600 seconds for the original observer, denied trace preflight and successful replay; retained creation/end timestamps bound those full wall intervals to 329 + 11 + 156 = 496 seconds. Each later sequential route's full elapsed time, including CPU work and GPU queue wait, counted against the budget. The final incident accounting was 4419.23 seconds, below the six-hour (21,600-second) limit. A completed route means the diagnostic router returned and its clock data was validated; it does not imply a sealed part or kit PASS.
