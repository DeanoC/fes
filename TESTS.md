# PCP5 LFB boundary fix verification

Base/head before the edit: `fcb7ca669105bcf4aa41ec64137a6a1c8e5a371f`.

| Command | Working directory | Result |
| --- | --- | --- |
| `PYTHONPATH=sources/misteross python3 -m unittest -v boards.de25nano.pcp5.test_fit_shell boards.de25nano.pcp5.test_boot boards.de25nano.pcp5.test_lean boards.de25nano.pcp5.test_video_mailboxes` | repository root | PASS; 16 tests, including `test_drives_or_observes_every_connected_dynamic_port` |
| `make sim-fes-pcp5` | `sources/misteross/` | PASS; Verilator simulations/lint and PCP5 unittest discovery completed, 16 tests OK |
| `git diff --check` | repository root | PASS; no whitespace errors |

No commit or push was made.
