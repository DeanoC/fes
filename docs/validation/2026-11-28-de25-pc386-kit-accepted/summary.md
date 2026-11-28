# DE25 `fes.pc386` (`486sx`) Kit D25 Hardware Acceptance (2026-11-28)

Exact-package hardware acceptance pass on Kit D25 (`de25-j8g`, serial `TRWU8J8G`) advancing `de25_tier1.machines[pc386]` (`fes.pc386`) from `sealed` to **`kit-accepted`**.

## Package & Kit Environment

- **Core ID / Model:** `fes.pc386` (`486sx`, [DE25 smoke receipt](../2026-11-28-de25-pc386-sealed/smoke-receipt.json))
- **Package ID:** `96f14b2697e81979167a034b29296d57d1b5fb3a987bfbe9cdd8ed8d30df27a8`
- **`.fcore` SHA-256:** `213e914b156a270aa641b06ab48a58fcfa4f42338ebb95d0ffcab310956fbd16`
- **Package source revision:** `e6f1d16e6278e81bfa3a028c7f983ea9def934c6`
- **Kit D25 software bundle (`main` `d1fcfe3bf7df79f63f0c82c9d278c484f7644b43`):** `eb69cedf2ee20c0a3df3a98f9f95838cbb717d04b0a84607f46a273ec2858280` (`mister-runtime` SHA-256 `2a5c80b3eac9894a6ded3680a4eb7e0d2d9dec1585ce524645898537f5d8243f`)
- **Restored baseline bundle:** `cbf468031a31e6af75f385ced40b03f7d255bdf580c44353fb5518bf9736a1f6` (`21/21` checks PASS, MENU OCR verified)
- **SMMU delta:** `arm_smmu=0`, `c_bad_streamid=0`
- **Machine receipt:** [acceptance-receipt.json](acceptance-receipt.json)

## Phase Summary

### Phase A — `fes.persistence.words`, `fes.pc386.machine`, `fes.rtc.wall-clock`, `fes.media.ata-disk`

- Created persistence session `fpga-pc386-persist-acceptance-6dba712e49bb` (`initial_revision: absent`), saved preset `3` (`f4357e0a...`), verified optimistic-concurrency `409` on stale revision, confirmed Gen-1 (`753136b8...`) -> Gen-2 (`6b6037e8...`) -> preset-`0` round-trip (`48cb1e1b...`).
- Verified FreeDOS `date` / `time` against UTC date `2026-11-28` ([phaseA-rtc.png](frames/phaseA-rtc.png)) and Gen-2 `C:\PERSIST.TXT` (`17` bytes, `4` delta chunks, [phaseA-ata-relaunch.png](frames/phaseA-ata-relaunch.png)).

### Phase B — DOS Acceptance Corpus & HID/Audio Conformance

| Title | Preset | HDMI (`1920x1080`) | HID / Audio / Save | Frame |
| :--- | :--- | :--- | :--- | :--- |
| DOOM (`pmode`) | `0` | `mean=22.02`, `dark_inner_rows=0` | `mouse_key_frame_delta=0.1218`, `peak_rms=2504` (`10/69`), `DOOM/DOOMSAV0.DSG` (`25350` B, `5` chunks) | [phaseB-doom-e1m1.png](frames/phaseB-doom-e1m1.png) |
| Wolfenstein 3D (`real`) | `0` | `mean=38.31`, `dark_inner_rows=0` | `mouse_key_frame_delta=0.1947`, `peak_rms=3759` (`35/64`), `WOLF3D/SAVEGAM0.WL6` (`19273` B, `6` chunks) | [phaseB-wolf3d-e1l1.png](frames/phaseB-wolf3d-e1l1.png) |
| Ultima VI (`real`) | `1` (`286-12`) | `mean=74.06`, `dark_inner_rows=0` | `peak_rms=527` (`199/340`) | [phaseB-ultima6.png](frames/phaseB-ultima6.png) |
| Ultima VII: Black Gate (`xms`) | `3` (`386DX-25`) | `mean=5.3`, `bright=0.0455` | Booted title menu | [phaseB-u7bg.png](frames/phaseB-u7bg.png) |
| Ultima VII: Serpent Isle (`fpu`) | `0` (`max`) | `mean=11.15`, `dark_inner_rows=3` | Booted intro scene | [phaseB-u7si.png](frames/phaseB-u7si.png) |

### Phase C — Windows for Workgroups 3.11 (`wfw-msdos`, Nonce `NIFZJHY9051W`)

- `program_manager`: `pass` in `4.2s` ([phaseC-program-manager.png](frames/phaseC-program-manager.png))
- `mouse`: `pass` (double-click maximize + `Alt+Space+R` restore, `pointer=[208, 63]` on target `[204, 59]`, `counts_per_pixel=[0.25, 0.25]`, [phaseC-mouse-maximized.png](frames/phaseC-mouse-maximized.png))
- `dos_window`: `pass` (`opened_seconds=3.0`, `returned_seconds=2.5`, ATA readback `FESWFW DOS NIFZJHY9051W`, `10` delta chunks)
- `notepad`: `pass` (`returned_seconds=2.7`, ATA readback `FESWFW NOTE NIFZJHY9051W`, [phaseC-dos-type-note.png](frames/phaseC-dos-type-note.png))

*(Note: MS2109 HDMI capture outputs `~230` blue channel on WfW title bars and `~224–237` RGB on desktop grey, so the test runner used in-memory color thresholds matching MS2109 rather than editing `sources/misteross/scripts/pc386_wfw.py`.)*

### Restore Verification

- Before/after HDMI captures ([hdmi-before.png](frames/hdmi-before.png) -> [hdmi-after-restore.png](frames/hdmi-after-restore.png)), baseline `cbf46803...` restored, `21/21` checks PASS.
