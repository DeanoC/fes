# Working in FES

## Rules for all agents

Never rebase, force-push, or amend pushed commits on any PR branch or main. Update a PR branch by merging main into it. Don't push to a PR branch you weren't asked to work on.

Never pin a GPU vendor.

Nobody touches Deano's harness (~/harnesses on Powerboat) or its processes.

A core's locked nextpnr is only its last known good, not a required pin. If a newer nextpnr closes that core's timing, move the lock forward instead of changing RTL to fit the old version. Timing and seal checks still apply.

## PR workflow: lanes, merge gate, review, stacks, HIL, ops

This section is the shared rulebook for every agent (Codex, Cursor, Claude, Grok Bot) in DeanoC/fes, nextpnr, yosys and mistral.

### Lanes and labels
- `lane:lander`: Lander's team drives the PR to merge (fixes, review, CI, HIL).
- `lane:deano`: Deano and his side agents own it. Lander's team does not touch it.
- `needs:design`: too big for a merge-fix. Add it together with `lane:deano` to hand a PR back.
- An unlabelled ready PR counts as `lane:lander`.
- Draft means only "not ready for review". It is not an ownership signal.
- To hand off a PR for merge, run a `@codex review` cycle until Codex reports okay (no major issues) or only nitpicky (P3) findings, then mark the PR ready (not draft), add `lane:lander`, and comment why and what is left.
- To hand off between lanes otherwise, swap the lane label and comment why and what is left.
- Take `lane:deano` work only when Deano assigned it to you.

### Merge gate
Merge only when all of these hold:
- The PR is ready (not draft) and in `lane:lander` (for Lander merges; Deano merges `lane:deano` PRs or tells Lander to).
- The head SHA is exactly the one checked.
- CI is green: `gh pr checks N --json name,bucket --jq 'if length==0 then error("no checks") else map(select(.bucket!="pass" and .bucket!="skipping")) | length end'` exits 0 and prints `0`. Any error, no checks, or a non-zero count means not green.
- 0 unresolved review threads.
- A clean SuperGrok or Codex review on the exact head (okay / no major issues, or only nitpicky P3 findings). One exception: a clean review carries over to a new head that only adds a merge from the base branch, when the PR's own diff against its base is unchanged and CI is green on the new head.
- HIL is PASS on the exact head, N/A, explicitly waived by Deano, or pending nightly qualification for shared RTL or a D12 closure-only sweep under [D12](#shared-rtl-under-d12), but only after the protected main nightly qualification has produced a first baseline. Until then, those PRs need normal pre-merge exact-head kit HIL. Record the disposition per affected cell on mixed PRs. HIL N/A means no kit test applies: the PR changes no kit-run bitstream, firmware or runtime (docs, CI, host tooling only), or the PR is bare-metal TamaGo work under `platform/embedded/` (which cannot be tested on the Linux-focused Kit D25 `de25-j8g` yet). pc386/i386 changes need DE10 kit HIL with restore verified (386 is DE10 tier 1). Outside the shared RTL deferral, DE25 Linux hardware changes use Kit D25 (`de25-j8g`, serial TRWU8J8G) and require PASS on the exact head with the restore diff verified. A pass on a diagnostic build does not count.
- The base branch is live, and no open PR uses this head branch as its base.
- Stacks merge top-down. After each merge, the next PR's tree must equal the reviewed tree, or it needs a fresh review.

Merge authority: Lander may merge `lane:lander` PRs in fes, nextpnr, yosys and mistral itself, only after the full gate passes, with `gh pr merge N --squash --match-head-commit <sha>`, and sends Deano an FYI after each merge. Deano merges `lane:deano` PRs or tells Lander to. Other agents do not merge.

### Review
- Before handing a PR off to `lane:lander` for merge, run a `@codex review` cycle (comment `@codex review` and address findings) until Codex reports okay (no major issues) or only nitpicky (P3) findings.
- One full review, then re-reviews check only the fix.
- P3s never block. File a follow-up issue instead.
- Budget is 2 review rounds. After that the PR goes to one owner for a bigger fix, or to `needs:design` + `lane:deano`.

### Stacks
- Max stack depth is 2. Land deeper work on main behind feature flags.
- One owning agent per stack, end to end.
- Batch fixes. Update a PR branch from main (by merge, never rebase; see the rules at the top) only when it is needed: a conflict, or a main fix the PR depends on. Don't merge main in just to stay current.
- A clean review carries over across base-only merges (see the merge gate exception).

### PR size
- Prefer one PR per coherent feature or milestone, not one PR per step.
- Don't mix unrelated subsystems in one PR.
- Don't split work into stacked chains. Stacks stay at most 2 deep.
- Put unfinished new work behind a feature flag and land it on main (trunk-based) instead of holding long stacks. A flag gates new code that is not done yet; it is not a compatibility shim. Don't use flags to keep old paths alive, and remove the flag when the work is finished (see "Delete superseded code" below).
- Small PRs are still right for isolated fixes.

### HIL
- Run pre-merge HIL in parallel with review. For deferred shared RTL or a deferred D12 closure-only sweep (only after a first nightly baseline exists), run applicable HIL against the frozen nightly candidate on the designated kit. Use kit A if kit B is busy.
- Select Kit D25 for Linux DE25 board, package, runtime or image paths. Powerboat HILQ routes these classes only to J8G and runs the exact-head D25 runner under lander-watch with an explicit cap; A/B paths retain their existing runners. DE25 work stays on Quartus Pro 26.3 and uses the managed DE25 HIL flow; a DE10 pass does not satisfy it. Bare-metal TamaGo work (`platform/embedded/`) cannot be tested on J8G yet: do not request J8G HIL in handoffs, and include `tamago` in the PR title so Lander knows how to test and merge it (use host tests, QEMU, and DE25-Nano cross-builds instead; never touch `TRWU8CBL` unless explicitly assigned by Deano under its lease). Select Kit A or Kit B for DE10 paths.
- Stop after 2 FAILs on the same head and fix instead.
- Report HIL as started only once the kit is claimed in its status file (see Shared kits below) and the test bundle, image or core under test is loaded on it. A core-only run does not need a bundle install or reflash.
- For Kit A/B, restore exactly the baseline bundle and image named in its status file. For Kit D25, follow the serial-bound restore record and verifier in `docs/de25-kit-hil.md`. Log a kit FREE only after the applicable restore checks pass. Baselines are promoted only from main HIL passes.

### Kit HIL baseline tracking
- The kit HIL baseline (shared host plus kit agent and software, recorded in `current.json` in Powerboat's hil-queue) tracks main. Do not pin it to an old host.
- DE25 is a standard development kit on the same claim, lock, exact-head HIL, restore and recovery rules as DE10, using only Kit D25 (`de25-j8g`, serial `TRWU8J8G`). Its independent `current-restore-de25.json` promotion runner builds exact-main MENU and ZX81 with Quartus Pro 26.3, requires both exact-main smokes and verified restore, and updates only that record. The DE25 timer remains enabled only after a clean promotion. Use the serial-checked J8G recovery procedure in `docs/de25-kit-hil.md`; never touch TRWU8CBL or its serial ports.
- Powerboat's `lander-baseline-promote.timer` checks every 15 minutes; `lander-baseline-nightly.timer` is the 02:30 Europe/Sofia backstop. Both start `lander-baseline-promote.service`, which runs `baseline-auto.py`. The [tracked poller and its adoption procedure](docs/kit-sharing.md#baseline-promoter-source-and-adoption) compare the complete range from the published baseline commit to `origin/main`, passing that baseline as `--since` to `post-merge-promote.sh`. Merging the tracked source does not install it; verify adoption on Powerboat before relying on this behavior. Let this automation handle main updates; do not run a manual promote after each qualifying merge. The promotion lock is non-blocking: if another run holds it, the timer records `AUTO_WAIT` and leaves the candidate for a later pass. A direct run without `--since` checks only the tip commit, so it does not catch up multiple unchecked commits.
- Baseline promotion considers every non-documentation, non-test file under `sources/FogCast/`, `sources/libmister-runtime/`, `sources/mister-packages/`, `platform/` and `image/`, plus `Makefile`, `scripts/build.py`, `scripts/kit_software.py` and `scripts/environment.py`. ABI or capability changes, and any `abi_path` edit, select hil-queue `core+sw`; that classification does not decide whether to promote the baseline.
- `promote-baseline.sh` builds from fetched main only. It smokes available kits and logs busy kits as `BUSY`; if neither kit is free, maintenance waits for Kit B's lock until it is `FREE`, then continues. It publishes `current.json` only after smoke and activation succeed and keeps the previous baseline. A failed candidate is latched and reported rather than retried automatically.
- `rollback-baseline.sh` restores the previous host, databases and software. Automatic rollback uses it.
- The `hilq.py` dispatcher writes `baseline.json` and a gate entry for dispatched runs. Promote smoke writes `baseline.json` and `stamp.json`; `baseline_change` appends `BASELINE_CHANGE` to `~/lander-poller/gate.log`. Direct `hil-run.sh` and `hil-core.sh` runs do not write that stamp, so runs started outside hilq or promote have no `baseline.json`.
- PRs that bump the ABI or add a capability use the hil-queue core+sw mode: the sealed core runs against a host and kit software built from the PR head, so they do not wait for a promote.
- The host and agent keep accepting the previous ABI minor version (`fes.computer` 1.0 alongside 1.1), so open PRs survive a promote.
- The scripts live in `~/lander-hilq` on Powerboat.

### Toolchains
- Quartus is primary for DE25, pc386, PC/XT and the DE10 ZX81 family (ZX81, ZX80, TS1000, TS1500). nextpnr is advisory for those.
- Use Quartus wherever nextpnr timing closure is hard (Deano, 15 November 2026). An advisory nextpnr table for such a core lives in `config/advisory-pnr-recipes.toml`.
- DE25 is Quartus-only and needs Quartus Pro (Agilex 5). Both Powerboat and the 3090 box (fes-build-3090) have Quartus Pro 26.3 and can build DE25. Quartus Pro may run on either (Deano, 21 Nov 2026, replacing the 31 Oct "never run Quartus Pro locally on Powerboat"); `quartus_jobs.py pick` chooses by free slots and memory.
- Cyclone V is the primary platform and builds with Quartus Lite on Powerboat or chip-30x0-ai-dev (same install and `quartus_sh` digest).
- Every Quartus run holds the Quartus lease: one slot of the build host's pool for its edition, sized to that host's RAM ([design](docs/design/quartus-hosts.md)). The pool is read from `$FES_QUARTUS_POOL_FILE`, else `~/.config/fes/quartus-pool.toml`, else `/etc/fes/quartus-pool.toml`; the in-repo table is only the fallback. A host in none of those is refused (`FES_QUARTUS_ALLOW_UNLISTED=1` is the one-off opt-in for a machine that is not a build host). `locate_quartus` in `sources/misteross/scripts/quartus_tools.py` takes it, so producers and fit scripts hold it without asking; a runner with several seeds takes `quartus_lease(edition)` once per seed so others can interleave. An audit hook refuses a licensed `quartus_*` program from a process that holds no lease. For a shell script or a manual `quartus_sh`, run it under `python3 scripts/quartus_jobs.py run --edition lite|pro -- …` from `sources/misteross`. Never wrap a job in a private lock, never unlink a slot file, and keep Lander's `/tmp/lander-quartus-*.lock` files: each is the last slot of its host's pool. `tests/test_quartus_lease.py` fails on an unleased Quartus invocation.
- To use whichever build host has a free slot, run `python3 scripts/quartus_jobs.py remote --edition lite|pro -- COMMAND` from a pushed commit: on the host `pick` chooses, it checks that commit out clean into a new run directory under `/data/projects/fes-quartus`, runs COMMAND there under the lease, and replaces `{run}` in COMMAND with that run directory and `{cache}` with the host's toolchain cache. When both local hosts are full and `~/.config/fes/gcp-burst.toml` is configured, `quartus_jobs.py remote` automatically wakes and spills onto `fes-gcp-burst` (use `--no-burst` to stay local-only). Quartus output never goes to `/tmp` (Powerboat's `/tmp` is a shared 32 GB tmpfs).
- For multi-target or full-tier Verilator simulations (`pcxt`, `pc386`, `coleco`, etc.) when local hosts are busy or running Quartus fits, run `python3 scripts/sim_jobs.py remote --core <family>` (or `-- <make-targets>`) from a pushed commit; it prefers idle local hosts first and spills to `fes-gcp-burst` automatically.

### Shared RTL under D12

- **Merge to main.** For a change to RTL compiled by multiple machines or board variants, identify every affected core, board and product lane from the transitive compiled inputs, including generated RTL and includes. If coverage is uncertain, widen it to all possible consumers. On the reviewed head, pass the shared-block and affected consumer simulations and synthesis for each affected product configuration. Record the head, cells, commands and results on the PR. Mark physical qualification pending nightly only after the protected main nightly qualification has produced a first baseline; until then, shared-RTL PRs need normal pre-merge exact-head kit HIL like any other RTL change. These checks admit the source change to main. Core-specific RTL, producer, firmware, runtime and release-selection edits in a mixed PR still owe their own applicable merge checks.
- **Nightly qualification.** Freeze one main SHA and compare each cell with its last qualified selection. Include pending cells from failed or missed nights. Run the combined simulations and synthesis, then route and seal each affected final cell once per candidate using its normal product recipe, including required seeds, timing gates and applicable exact-artifact HIL. Preserve each board's kit, restore and evidence requirements. Record the contributing changes, source SHA, package and companion digests and results. Only promote cells that pass; promote dependent artifacts as a compatible set. A failure stays pending under Lander. Failed cells stay on the last qualified build. A nightly failure is never a reason to revert a merged PR.
- **OS and Tenfoot releases.** Select the last compatible qualified cores and board-specific MENU by immutable identity and record the selection in release evidence. Verify the selected board, runtime/driver capabilities, declared interfaces and required companions against the release. If a required cell has no compatible qualified selection, hold that release until one qualifies. Continue the release's own software, image and applicable hardware checks. A nightly pass qualifies the exact combined artifacts.

### Hard rules
- No rebase, force-push or amend.
- Never relax timing or seal checks.
- For design-v1 records, audited packaging/recording edits do not move `BUILD_ID` and require no rebuild, reseal or HIL when the original sealed package and record are reused unchanged. Toolchain drift is advisory for reuse; rebuilding with a different execution needs fresh timing/seal checks and applicable exact-artifact HIL. A design ID alone is never exact artifact acceptance. The following measured D12 exception still applies to legacy records, the one-time design-ID migration, and design-generating producer changes without RTL edits.
- `design-v1` is frozen; never edit its sets. `design-v2` (#1984, [design](docs/design/rtl-frontend-lanes.md#design-identity-policies)) keeps every v1 rule and adds two roles that leave the design ID but stay in the record identity: `evidence` (the i386 oracle, the lockstep suite less `yosys_netlist.py`, the pc386 lockstep runners, and fes.pcxt-dos's Verilator lint configuration, testbench C++ and testbench tops under `cores/fes-pcxt/sim`), with its own `identities.evidence` digest, and `firmware-generator` (the pc386 firmware recipe and `firmware.lock`), whose output digests, `rom_hex` included, the record's `firmware` parameter must carry. Never give either role to a file a compiler reads or code the seal process runs. Adding a file to `oracle_sources.toml` adds it to `EVIDENCE_INPUTS` in the same commit; the v2 sets are append-only and never take a path a sealed v2 record holds. A v1-to-v2 move is a one-time design-ID migration and takes a normal reseal. An evidence-only change does not by itself allow reuse of a sealed package: that needs a fresh full lockstep on the current suite against the regenerated CPU netlist (#1984 S3). For fes.pcxt-dos (on design-v2 since #2096), a lint configuration or testbench file added under `cores/fes-pcxt/sim` goes into `PCXT_EVIDENCE_INPUTS` in the same commit; `sim_fes_pcxt.py`, the `.S` programs and the BIOS and FreeDOS locks stay design because the seal runs or reads them. After an evidence-only change there, the sealed fes.pcxt-dos package may be reused once the pcxt sim targets pass in CI on the new configuration (Deano, 22 Nov 2026). That means the full pcxt suite, `sim-fes-pcxt-dos` included: a PR touching `cores/fes-pcxt/sim` runs it in place of the smoke tier (`FULL_TIER_INPUTS` in `scripts/ci_simulations.py`).
- For actual shared RTL changes, apply [nightly qualification](#shared-rtl-under-d12). The following measured exception covers a different case. A change that moves a core's `BUILD_ID` only through its build record or source closure (a producer script, lock or helper edit, with no RTL change) needs no reseal or HIL when the PR shows all of: the core's Yosys netlist (for a native Quartus front end, its QSF) is byte-identical to main apart from the `BUILD_ID` constant and from file paths in `src` attributes (the checkout and the tool install directory: a toolchain at the same commit is the same toolchain wherever it is installed); a build with the PR's tooling and main's `BUILD_ID` reproduces main's RBF byte for byte; and the PR's own build passes the core's normal timing and seal gates. Until the protected main nightly qualification has produced a first baseline, a full core still owes all three conditions pre-merge. After that baseline exists, the PR records the netlist comparison (the first condition) for each affected core pre-merge; the RBF reproduction, the timing and seal gate and the HIL move to the nightly candidate, as for shared RTL. A failed netlist comparison means the core counts as touched and keeps every pre-merge gate. "Main" in those comparisons means the PR's current merge base. Merging main forward does not by itself void recorded evidence: a comparison still holds for a core whose compiled source set is unchanged between the old base and the new one and whose route-deciding inputs are unchanged too — its toolchain lock, its timing and pin constraints, and its placement recipe. Where any of those moved, the RBF comparison must be re-measured for that core even where its netlist is byte-identical, because a different router, constraint or seed list places the same netlist differently. A core whose compiled source set did change still keeps its recorded comparison where main's own netlist is byte-identical at the old base and the new one, apart from the `BUILD_ID` constant and the paths this rule already exempts. Run both sides with one tool install, and in the same checkout path where that is possible, so the comparison is byte-identical with nothing normalised away. Record both digests, and the command that produced them, in the PR's validation record. That measurement is the only thing that carries: that a change looks inert is not evidence that it is. Where the netlist moved, the comparison is re-measured however small the source change was. Quartus maps a different `BUILD_ID` constant differently, so resource counts and the RBF may differ; that alone does not need a reseal. Any other difference needs the core's normal reseal and HIL. (#1581, D12)
- For a core the support matrix records at `check_level: reduced`, that same closure change owes only the first of those three: its netlist comparison is still measured and recorded exactly as the rule above says, and the RBF reproduction, the timing and seal gate and the HIL are not expected of it. A netlist that is not byte-identical puts that core back under the full rule, as does any change that touches the core's own RTL, programs, toolchain lock or placement recipe, and as does any change that ships it. The levels are derived in `docs/support-matrix.py` from the quality ladder in `docs/plans/forward-plan.md` and are listed in [the support matrix](docs/support-matrix.md): they say which cores a sweep is not about, and they never lower a gate on work being done to a core, which the rule above this one still forbids. (#1863, accepted 2026-11-15)
- Do not close PRs without Deano's OK.

### Ops
- Check disk before launching a job. Refuse under 30G free.
- Every job needs a heartbeat and a Quartus time cap, and notifies on finish or fail.
- When stuck or looping, change approach and say what changed.

### Machines
- Powerboat does HIL, the kits and capture. DE25 capture is `/dev/v4l/by-id/fes-ms2109-hil`; never open the raw MS2109 device.
- The 3090 box (chip-30x0-ai-dev, also called fes-build-3090) is the second Quartus/CI builder, with Quartus Pro 26.3, and builds DE25 alongside Powerboat. It has 16 cores and 23 GB, so its Quartus pool holds one Pro job, or one Lite job beside it.
- Powerboat has Quartus Pro 26.3 (DE25/Agilex 5) and Quartus Lite (Cyclone V, the primary platform).
- `fes-gcp-burst` (optional on-demand GCE `c3d-standard-16`, 16 cores / 62 GiB usable RAM, 2 Pro + 3 Lite slots, Frankfurt `europe-west3-a`) is the cloud overflow builder for Quartus compiles (`quartus_jobs.py remote`) and Verilator simulations (`scripts/sim_jobs.py remote`). It wakes only when local hosts are busy and powers itself off after ~15 minutes idle ([setup guide](docs/gcp-burst-host.md)).

## PR scope

- One scope per PR. Don't bundle unrelated fixes.
- The PR body says `Closes #N` for the issue it resolves. Agents may open that issue themselves when opening the PR.
- Small, self-explanatory PRs may skip the issue and the `Closes #N` line.
- Before opening a PR, check for an open PR that already covers the change, and don't duplicate it.
- Stay inside the repo and the scope the task names.

## Shared kits and Powerboat (READ FIRST)

Outside agent sessions have ignored these rules. Obey them.

1. MUST claim the kit before you touch it, and log the result when you
   finish. There is no separate Powerboat host claim. Record owner, PR,
   and start time in that kit's Powerboat status file:
   `~/kit-status/kitA-STATUS.md`, `kitB-STATUS.md`, or
   `de25-TRWU8J8G-STATUS.md` for Kit D25. That
   log is the single source of truth. NEVER take a kit that is leased or
   claimed by someone else. NEVER use a Slack reservation, and NEVER
   require a person to be present.
2. Kits A and B are both designated test kits. They are interchangeable.
   DE25 paths use Kit D25 (`de25-j8g`, serial `TRWU8J8G`); never substitute
   a DE10 kit for its HIL gate.
3. When a task installs a bundle, install that PR bundle on the kit's
   running image. A core-only run that does not change the bundle does not
   install one. Software goes before the image: before an image change,
   activate a bundle the new image accepts (`fes-update` refuses an image
   whose menu interfaces the selected bundle lacks). After use, restore the
   designated baseline image and bundle the status file names, and log that
   restore. Activating the baseline bundle does not change the booted image.
   If the booted image is not the named baseline, first activate the
   baseline bundle if the running image accepts it, then restore that image
   and verify the boot; otherwise restore and verify the image, then
   activate the baseline bundle. Verify the active bundle before logging the
   kit restored. Confirm the kit is idle and lease-free before you release
   it.
4. MUST keep Kit B's `u-boot.txt` line `usb-storage.quirks=152d:0583:i`.
5. Destructive actions need Deano's explicit OK: reimage, an image or
   boot-config change, killing other people's processes, and closing PRs.
6. These stay pre-approved: deleting old images (keep the running image
   and the previous one), SD reburn, and bundle install-then-restore.
   Never delete a factory or known-good rollback image. Before an SD
   reburn, verify the device path is that kit's SD card.
7. NEVER use broad `pkill` or `killall` patterns on Powerboat (for example
   `pkill -f run.sh`). Kill only PIDs you started. Give your scripts
   distinctive names.
8. NEVER run interactive OAuth or browser logins on Powerboat. Its harness
   `BROWSER` setting makes `xdg-open` loop and fork-bomb the host.

Firmware, ROMs, media and software may be placed on either kit. Use the
applicable kit lease and supported install, activation or media-delivery path;
these rules do not require keeping those artifacts on a host or Powerboat.

GPU jobs follow the [Shared GPUs](#shared-gpus) section.

The four first-party modules develop only in this repository. Their former
standalone repositories are archived; never send work or PRs there. Go import
paths and dated provenance may keep the old names.

## Start every task here

1. Read [README.md](README.md) and [the project map](docs/project-map.md);
   add [core status](docs/core-status.md) when a described core is involved.
2. Pick the owner below, state the change and its bounded scope, and preserve
   unrelated work. The user's task defines the scope.
3. For component edits, read that component's `AGENTS.md`, `README.md` and the
   architecture section for the path you change, then trace that path.
4. Commands are in [the development guide](docs/development.md). Resolve stale
   prose against the code and [current boundaries](docs/component-boundaries.md).
   Plans and dated validation records are context, not instructions
   ([documentation index](docs/README.md)).

## Choose the owner

| Work | Owner |
| --- | --- |
| Component selection, compatibility, orchestration, image assembly (`image/`) and integration evidence | FES |
| UI, game library, host services, network-facing target agent | FogCast |
| FPGA programming, physical lifecycle, media/input delivery and hardware recovery | libmister-runtime |
| FPGA source builds, RBF provenance, simulations and compiler recipes | misteross (`sources/misteross`) |
| Shared board/protocol/source definitions and their schema/emitter | mister-packages |

Physical transitions stay in the runtime; network/session coordination stays in
the FogCast agent. Main_MiSTer is a comparison reference, not a dependency. Core
settings and progress follow the [core persistence guide](docs/core-persistence.md);
never infer persistence from a display name, package path or raw RBF.

## Change and validate

- One task, one FES worktree at `out/dev/<task>` and one branch, covering
  every affected module. Agree file ownership before parallel edits.
- A shared-definition change regenerates its consumers in the same change
  (`make generate`, then `make check`).
- Use the component's focused tests while developing, then `make test-changed`
  and parent checks. `make dev` is the incremental native integration build;
  keep cold `make build` / `make verify` and Quartus for stabilized integration.
- Parent builds use committed module bytes. Never claim a build tested edits it
  did not select.
- Delete superseded code; don't keep it. When a replacement lands, remove the
  old path, its tests, build targets and docs in the same or the next PR. Don't
  add compatibility shims, fallbacks or "kept for older kits" branches: both kits
  are test kits and an SD reburn is pre-approved. Removal needs no special
  justification. Keeping legacy code does. [#871](https://github.com/DeanoC/fes/issues/871)
  tracks the current list. `make deadcode` fails CI on unused Go functions,
  types, fields and variables; delete what it reports.

## Toolchain pin bump checklist

- A committed toolchain pin bump is deliberate adoption and must force-build every core it touches before merging; a design-cache hit does not satisfy this check. A newer available compiler alone is advisory and does not require moving a lock.

## Pre-release development and review

FES has not made a release. Optimize routine work for a short edit/test/play
cycle. Use the affected checks and the changed artifact's hardware path;
do not run a full host/image/core campaign for every ready PR.

- The default OS image contains MENU display firmware and the locked idle
  RBF. Install playable cores independently through the catalog. A software
  or OS change does not require rebuilding or qualifying every playable core.
- Host changes use a private host. Kit agent/runtime/UI changes use
  `make kit-software` and the existing install/test/restore procedure on the
  running image. Core changes prepare and test the affected package.
- Docs, tests and CI tooling need no kit deployment. Image/boot changes
  still need a boot test; use `scripts/hil_plan.py` to identify deployed
  consumers rather than treating a build-tool edit as deployed software.
- Start with focused tests, then `make test-changed` and relevant parent
  checks. Full regression campaigns, exhaustive instrumentation and
  reproducibility checks belong to scheduled runs or explicit integration
  milestones. Do not repeat successful checks without a changed input,
  failure or unresolved concern. Reuse passing CI software evidence for the
  tested inputs; a kit smoke test does not require rerunning the full host
  suite on Powerboat.
- Review is still required to merge. A ready PR carries its changed artifact,
  completed checks and the specific remaining hardware check so Grokbot can
  run the appropriate path. Do not substitute an all-core build for that plan.

See [modular updates](docs/modular-updates.md#remaining-installer-separation)
and [the forward plan](docs/plans/forward-plan.md) for OS, software, core and
room installer separation.

## Hardware, media and releases

- Managed kits install immutable userspace bundles and queue activation at the next
  free lease boundary; see [kit software releases](docs/kit-software-releases.md).
  When the task installs a bundle, install that PR bundle on the kit's running
  image. A core-only run that does not change the bundle does not install one.
  Software goes before the image: before an image change, activate a bundle
  the new image accepts ([image compatibility](docs/kit-software-releases.md#image-compatibility)).
  After use, restore the designated baseline image and bundle named in the
  status file and log that restore. Activating the baseline bundle does not
  change the booted image. If the booted image is not the named baseline,
  first activate the baseline bundle if the running image accepts it, then
  restore that image and verify the boot; otherwise restore and verify the
  image, then activate the baseline bundle. Verify the active bundle before
  logging the kit restored.
  Bundle install-then-restore is pre-approved. A successful selection stays
  installed, and nothing restores a stock bundle automatically; the return to
  the baseline bundle is an explicit activation of the ID in the status file.
  Do not put another task's release in place of that baseline, require matching
  host commits, or put file overlays on a kit.
- A build never authorizes deployment. Kits A and B are both designated test
  kits and are interchangeable. Claim one in its status file and hold the
  session described in [kit sharing](docs/kit-sharing.md). Never bypass
  another owner's lease with direct programming.
- Report which kind of evidence you have: host-only check, hardware diagnostic,
  or exact-artifact hardware acceptance. A new profile inherits no acceptance.
- `make media`, `make verify-media` and `make rollback-media` hold the media
  lease and never write a block device; see [bootable media](docs/bootable-media.md).
  Change `media/current` only through these leased commands. Writing a physical
  card needs an explicit device path plus the kit lease. An SD reburn of a
  designated test kit is pre-approved. Verify the device path is that kit's
  SD card before writing.
- Versioned appliance images follow [appliance releases](docs/appliance-releases.md):
  preserve factory, known-good, previous and loop-referenced images, and verify
  the booted image identity after reboot.

## Shared GPUs

Powerboat (AMD, HIP; GPU0 and GPU1) and the CUDA box `chip-30x0-ai-dev`
(RTX 3070 and RTX 3090) are shared by agents and by Deano's Codex harness.
All GPU jobs on those hosts go through `gpu-run`: one `flock` lease per GPU,
first come, first served, and `gpu-status` shows the holders.
Lander uses `--owner lander` and `GPU_LEASE_MAX_PER_OWNER=2`, so Lander holds
at most 2 GPUs at once. Nobody kills a GPU job. Deano's Codex harness jobs
are legitimate and must not be killed; they wait their turn like everyone else.
GPU work on an Apple silicon Mac (nextpnr built with `-DGPU_ROUTER=METAL`) goes
through the same `gpu-run`, which leases its one Metal GPU as id 0.

nextpnr routing on HIP, CUDA, Metal and CPU gives bit-identical route outcomes. HIP,
CUDA and Metal timing and route evidence are interchangeable: references, pins, seed
results and replays from any of them remain valid on the others. This is route-result
equivalence only; production builds, promotion and seal evidence still require an
authenticated live HIP or CUDA backend as producer validators require, and they do
not accept Metal yet. Registered producers reject CPU-reference fallback
(`NEXTPNR_REQUIRE_GPU=1`), so CPU replays can inform experiments only. HIP, CUDA
and Metal builds share a design-v1 `BUILD_ID` when their design inputs match;
backend remains part of toolchain and recording identity. The front end that
elaborates the logic is the same kind of input: on a design-v1 record `front_end`
(`yosys`, `quartus-lite`, `quartus-pro`) and its program digest are toolchain
parameters, so which compiler elaborates a design does not move that design's
`BUILD_ID`, and a front-end change is advisory for an already sealed design
rather than a rebuild. The record's `device_family` parameter is the deliberate exception (distinct
from the `device_family` a toolchain lock entry carries, which rides in
`toolchain_pins`): it names what the design is compiled *for* rather than what compiled
it, so it is a design input and a Cyclone V build and an Agilex 5 build of one
source set do not share a design identity. Exact artifacts are
identified by package/payload hashes, and hardware acceptance follows those
exact bytes even though timing and route evidence is interchangeable. Historical combined identities are unchanged. Among current core
package producers, Apple II, Atari ST, C64, Coleco socket-v2, Menu, Pong,
RAM Tester, RISC-V, SG-1000, SMS and Spectrum accept `--gpu-router {HIP,CUDA}`.
The ZX81 family's registered producer is Quartus Lite and takes no GPU option;
its advisory nextpnr producer still accepts `--gpu-router`. The pc386 Quartus
sealer accepts it too, but only to select which toolchain slot it
authenticates; it routes nothing on a GPU. On a CUDA host, select CUDA and its
matching toolchain. `gpu-run` leases a device, not a backend;
record the backend in the build record. Never require a separate HIP run or
discount CUDA or Metal evidence. Never set `GPU_LEASE_IDS` per job (it is a box
inventory override).

`scripts/gpu-run` holds one flock per GPU in the wrapper and runs the command
as a child. That child does not inherit the lock, so the lease ends when the
command exits even if it backgrounded other processes, and the kernel drops
it if the wrapper exits or crashes. `scripts/gpu-status` shows each GPU as
free or held, the holder metadata and age, and the waiting queue. Leases live
in `/var/tmp/gpu-leases` (directory mode `0700`, files mode `0600`) unless
`GPU_LEASE_DIR` is set. The directory must be on a local filesystem. A waiter
is admitted under the cap it started with, so a capped waiter already at its
allowance does not block another job from taking a free GPU.

On macOS `gpu-run` reads process identity from libproc instead of `/proc` and
checks the lease directory with `statfs(2)`. The Metal GPU comes from ioreg:
a Mac with one Metal device (every Apple silicon Mac) leases it as id 0, which
is also nextpnr's Metal device index; a Mac with several needs `GPU_LEASE_IDS`
and `GPU_LEASE_VENDOR=apple`. Metal has no visibility mask, so a grant exports
no mask and `GPU_RUN_DEVICE` is the physical id. Metal has no device nodes
either. A GPU route proves it used the leased GPU when ioreg shows a Metal user
client that nextpnr opened on it, or when nextpnr logs
`backend metal:<registry id>:... ready` with the leased GPU's registry id. CPU
fallback output fails the route, as on Linux.

Install on a host by symlinking the scripts into `~/bin` (the link target is
the checkout, so the scripts keep finding each other):

```sh
mkdir -p "$HOME/bin"
ln -sfn "$HOME/fes/scripts/gpu-run" "$HOME/bin/gpu-run"
ln -sfn "$HOME/fes/scripts/gpu-status" "$HOME/bin/gpu-status"
```

A Mac installs the same links from its checkout. macOS does not put `~/bin`
on `PATH`, so add it to the login shell too:

```sh
FES="$HOME/Projects/fes"   # the main checkout, not a task worktree
mkdir -p "$HOME/bin"
ln -sfn "$FES/scripts/gpu-run" "$HOME/bin/gpu-run"
ln -sfn "$FES/scripts/gpu-status" "$HOME/bin/gpu-status"
grep -qs 'HOME/bin' "$HOME/.zprofile" || echo 'export PATH="$HOME/bin:$PATH"' >> "$HOME/.zprofile"
```

`gpu-run --help` lists the flags. Waiting is the default; `--no-wait` exits 75
when the GPUs are not free.

## Timing-failure playbook (P&R misses)

This applies when a factory build, sweep, replay or nightly run misses timing on any core. Don't just reroll seeds.

A job must never patch a shared script or repro directory in place; each job works on its own private copy.

1. **Confirm the miss is real.** Replay the core's production recipe (seed, weight, critexp, every flag, env, timeout) on the same frozen `synth.json` and the same binary, using whichever GPU is free via `gpu-run`. If the old binary is in question, run a paired old/new replay as well. Record the GPU backend/device and whether it was contended.
2. **Never relax a constraint.** Don't edit the SDC/QSF clocks, add `--timing-allow-fail` to a signoff, loosen a seal, or lower a required clock. If closing would need any of these, stop and report.
3. **Work through the core's option matrix in order, within the budget:**
   1. the production seed list at the production weight (what the producer does already)
   2. timing weight variants {production, 300, 1000, 2000} × critexp {production, 2, 5}
   3. known-helpful fork flags, one at a time, on the best two weight/critexp pairs: `--arrival-pin-assignment`, `--isolated-lut-placement`, then both
   4. any core-specific entries listed in that core's recipe `playbook` table
   - **Seeds:** use the production seed + 2 per combination, unless the recipe says otherwise.
4. **Budget:** at most 6 GPU-hours per core per incident (ST: 10). Route everything
   through `gpu-run`, at most 2 GPUs per owner, FIFO, never preempting anyone else's
   job. Heavy sweeps and confirmation can use whichever GPU is free; HIP, CUDA,
   Metal and CPU have interchangeable route outcomes, subject to the live-GPU
   production evidence requirement above.
5. **Record every run**: core, fes SHA, synth hash, toolchain slot, full argv, env, seed, GPU, contended or not, per-clock fmax, route time. Archive `runs.jsonl` (and any bulk campaign logs) to Wizball (`wizball:/beast/archive/fes-validation/<date>-<core>-timing-playbook/` via `scripts/archive_validation.py`) and commit only the human-readable summary table plus Wizball pointer under `docs/validation/<date>-<core>-timing-playbook/`.
6. **If a combination closes** on at least 2 of 3 seeds, treat it as a candidate, not promotion evidence. Before promotion, rerun the full production build with the proposed recipe and require fresh timing evidence from that build, with its embedded `BUILD_ID` reflecting the new recipe; a frozen-`synth.json` sweep alone is insufficient. Record this build in the campaign evidence. The recipe-change PR contains only that core's recipe change plus the summary table and Wizball pointer under `docs/validation/<date>-<core>-timing-playbook/` (referencing the Wizball-archived `runs.jsonl` and its manifest digest). Include the run table and before/after per-clock fmax in the PR body as well. A recipe change follows the normal merge bar, including HIL for cores that ship in the image. A flag that helps one core is never made a global default.
7. **If nothing closes within budget**, the core stays on its current pin and recipe. File or update the core's timing issue with the run table and stop. Don't keep sweeping without Deano's OK.

Long term this matrix becomes an automatic, alphamister-style search over the same option space, with the same budget and recording rules.

## Finish with a handoff

State scope, base and result commit (or uncommitted diff), tests and results,
hardware evidence class, effects on module/shared contracts, and the next
integration step. Commit, push and open PRs as needed without further approval.
To be merged, complete a `@codex review` cycle until Codex reports okay (no
major issues) or only nitpicky (P3) findings, then mark the PR ready (not draft)
and put it in `lane:lander`. Merging requires review by Deano or another
agent/model reviewer; agents never merge on their own authority.
