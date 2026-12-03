# Quartus hosts and the lease

Every Quartus run in FES holds one slot of its build host's **Quartus lease**
for its edition. The lease is a counted pool of `flock` slot files on each
host, sized to that host's RAM, so jobs from producers, fit scripts, Lander's
automation and manual runs share a host without running it out of memory.
Before the lease, most Quartus callers took no lock, and three unleased board
compiles OOM-killed each other on chip-30x0-ai-dev on 20 November 2026 while
Powerboat sat idle.

## The rule

The guard's threat model, under Deano's ruling of 21 Nov 2026 ("Yes, scope
it"), is in the docstring of `tests/test_quartus_lease.py`. In short, it
catches accidental omissions in reviewed code, not deliberate obfuscation; the
runtime hook refuses unresolvable shell command words unless both leases are
held.

- `locate_quartus` in `sources/misteross/scripts/quartus_tools.py` takes the
  lease after it authenticates `quartus_sh`. A producer or fit script that
  finds Quartus through it holds a slot without asking, until the process
  exits.
- A runner that fits several seeds takes `quartus_lease(edition)` once per
  seed, around the Quartus programs of that seed, and calls `locate_quartus`
  inside a lease so it does not hold one for the whole run. Parallel seeds in
  threads each take their own slot (`scripts/quartus_fes_i386.py`,
  `scripts/fit_i386_device.py`).
- Importing `quartus_tools` installs an audit hook. It refuses to start a
  licensed Quartus program from a process that holds no lease for its
  edition. It looks through `run_logged.sh`, `bash -c` strings and
  `os.system`, and reads the child's environment, working directory and
  `PATH`: a bare name needs a lease for every licensed executable of that name
  on the child's `PATH` (so give a full path when both editions are on it).
  A licensed program is one whose directory's `quartus_sh` has a
  digest in `LICENSED_QUARTUS_SH`, which lists every committed
  `quartus.lock` digest, so test stand-ins are never leased.
- Not leased: `--version` and `--help` probes, and `quartus_pfg`, `quartus_cpf`
  and `quartus_pgm`, which convert or program an existing bitstream in seconds
  and a few hundred MB.
- A shell script, a manual `quartus_sh`, or a script whose bytes cannot change
  runs under `python3 scripts/quartus_jobs.py run --edition lite|pro -- …`
  (from `sources/misteross`).
  `run` holds the slot until every process of the job has exited, and `run` is a
  child subreaper, so a process orphaned anywhere in the job (left in the
  background, daemonized, or started by a producer with a scrubbed
  environment) is reparented to `run` and still counts. It stops the job at its time cap (`--cap-minutes`, default
  240): SIGTERM to every process, SIGKILL after a minute, exit 124.
  It prints a heartbeat every minute, also written to the run directory's
  `heartbeat` file. `run` and `remote` refuse a filesystem with under 30 GiB
  free (exit 75).
  Holding its slot, `run` waits for memory before it starts the command: the
  host's `MemAvailable`, less what every other slot holder's job may still
  grow into (its edition's peak less its current resident memory), must
  cover one more job. A host-wide lock serialises the check, so two jobs
  cannot both pass on the same free memory, and a job still waiting marks
  itself so that two waiters never reserve memory against each other. The
  time cap runs from the moment the slot is held, so it covers that wait. A job ended by a relayed signal
  exits nonzero even when its command trapped the signal. Every outcome
  (finished, failed, capped, refused, wrapper error) goes to
  `result.json` in the run directory and, when `FES_QUARTUS_NOTIFY` is set,
  to that shell command as JSON on stdin.
- `tests/test_quartus_lease.py` fails on any tracked script that could run a
  leased Quartus program unleased. Out of scope are tests (stand-in programs)
  and `docs/validation/` (frozen evidence of past runs).

## Pools

DE25 Quartus Pro project QSFs and build records request **8 parallel
processors per job**. The 3090 builder has 16 CPUs and one Pro slot, so that
job uses half its CPUs; Powerboat has 24 CPUs and two Pro slots, allowing both
slots to run an 8-thread DE25 fit concurrently.

| Host | RAM | Kept back | Pro slots | Lite slots |
|---|---|---|---|---|
| chip-30x0-ai-dev (fes-build-3090) | 23 GB | 8 GB | `/tmp/lander-quartus-3090.lock` | `/tmp/fes-quartus-lite-1.lock`, `/tmp/lander-quartus-3090.lock` |
| powerboat | 62 GB | 24 GB | `/tmp/fes-quartus-pro-1.lock`, `/tmp/lander-quartus-powerboat-pro.lock` | `/tmp/fes-quartus-lite-1.lock`, `/tmp/fes-quartus-lite-2.lock`, `/tmp/lander-quartus-lite.lock` |
| fes-gcp-burst (optional GCE `c3d-standard-16`) | 62 GB | 8 GB | `/tmp/fes-quartus-pro-1.lock`, `/tmp/fes-quartus-pro-2.lock` | `/tmp/fes-quartus-lite-1.lock`, `/tmp/fes-quartus-lite-2.lock`, `/tmp/fes-quartus-lite-3.lock` |
| any other host | | | `/tmp/fes-quartus-pro-0.lock` | `/tmp/fes-quartus-lite-0.lock` |

- Slots are tried in order. Each pool's last slot is the lock Lander's
  automation already takes as a whole-job mutex (`seal-remote.sh`,
  `lander-quartus-remote`). New jobs leave it to Lander while another slot is
  free, and a Lander job and new-scheme jobs never overlap on one slot. On
  chip both editions share that lock, because Lander takes it for both.
- A process whose ancestor holds a slot of the right pool already holds the
  lease. That covers `flock(1)`, which leaves its descriptor open in the
  command it runs, and a child of a leasing process (found in `/proc/locks`).
  So a producer that Lander runs under its flock does not wait on its own
  parent.
- Slot files are opened with `"a"`. They are never unlinked or replaced,
  because unlinking a held lock file would let a second job lock a new inode
  at the same path.

### Sizing

The budget for each host is: the sum of its distinct slots, each at the peak
of the largest edition using it, is at most RAM minus what is kept back.
`PoolTests` checks this.

| Job | Peak | Source |
|---|---|---|
| DE25 pc386 board fit, Quartus Pro 26.3 | 8.30 GB virtual (largest of the DE25 pc386 lane's board fits since 15 Nov) | `Peak virtual memory` in each run's `golden_top.*.rpt` on chip |
| DE25 ZX81 board fit, Quartus Pro 26.3 | 5.59 GB `quartus_fit` VmHWM | `/proc/<pid>/status` of Lander's 21 Nov baseline build on chip |
| pc386 machine fit on Agilex 5 (`fit_i386_device.py`) | 6.11 GB `quartus_fit` VmHWM | the same, on x87 slice 6's fit |
| DE10 pc386 Lite seal, Quartus Lite 17.0.2 | 5.65 GB virtual (largest of 18 seals since 17 Nov) | `Peak virtual memory` in `top.*.rpt` under `/data/projects/fes-pc386` on chip |
| pc386 machine fit on Agilex 5, leased run (`fit_i386_device.py --device de25 --design machine`) | **5.93 GiB RSS**; Quartus reports 7.79 GB virtual | `quartus_jobs.py run` on Powerboat, 21 Nov, commit 2290d767a |
| DE10 ZX81 Lite seal, leased run (`build_fes_zx81_quartus.py`) | **2.20 GiB RSS**; Quartus reports 2.74 GB virtual | the same |

Powerboat keeps 24 GB back because it also carries Deano's harness, the
kits, GPU routes and other sessions' simulations. On 21 Nov its baseline with
no Quartus job ran 14–23 GB used, of which the harness processes were about
1.3 GiB resident; 24 GB covers the top of that range. Its pools then use at
most 36 GB (two Pro and three Lite jobs at their peaks), leaving 2 GB spare.

Quartus reports peak *virtual* memory per stage, which bounds resident memory
from above. In the two leased runs, resident memory over the whole job, summed
across every descendant process, peaked at 76–80% of Quartus's reported
virtual peak. The DE25 pc386 board fit (8.3 GB virtual; its shell is not on
main yet) and the pc386 Lite seal (5.65 GB virtual) therefore come to about
6.6 and 4.5 GiB resident. `PEAK_RSS_GIB` is 9 for Pro and 6 for Lite: the
virtual peaks rounded up, which leaves room for what a 5-second sample misses.
chip's pool then fits one Pro job, or one Lander job, beside one Lite job
(9 + 6 = 15 of 15 GB). Powerboat fits two Pro and three Lite (36 of 38 GB),
leaving the rest for Deano's harness, the kits and GPU routes.

## Running on whichever host is free

```bash
cd sources/misteross
python3 scripts/quartus_jobs.py status            # this host's slots and holders
python3 scripts/quartus_jobs.py pick --edition pro
python3 scripts/quartus_jobs.py remote --edition lite -- \
    python3 scripts/build_fes_zx81_quartus.py --cache-root {cache} --package-output {run}/package
```

`pick` probes the local hosts (`powerboat`, `chip-30x0-ai-dev`) first over SSH. It reads `/proc/locks` and `MemAvailable`,
so the probe contends for nothing. It chooses a local host with a free slot and the
memory for one job, then the most free slots and memory. It chooses freely
for both editions: Deano allowed Quartus Pro on Powerboat as well as chip on
21 Nov 2026, replacing the 31 Oct rule "never run Quartus Pro locally on
Powerboat" (Lander's fixjob note and seal-remote.sh still carry the old rule;
they are Lander's to update). A free slot on a host without
the memory for one job does not count. When neither local host is ready and
`~/.config/fes/gcp-burst.toml` (or `/etc/fes/gcp-burst.toml`) is present,
`pick` probes `fes-gcp-burst` and `remote` automatically wakes it via
`scripts/gcp_burst.py` (pass `--no-burst` to stay local-only; see
[GCP burst host setup](../gcp-burst-host.md)). When no host is ready (or the host
named by `--host` is not), `remote` waits and probes again every minute; it
never dispatches onto a host below the memory threshold. A host that does not
answer, or answers garbage, counts as one failed probe. `remote` takes only a commit on an `origin`
branch, because that is the remote the build host fetches.

`remote` builds only a pushed commit. On the chosen host it fetches that
commit into a blobless mirror this tool owns (`/data/projects/fes-quartus/mirror.git`),
then adds a detached worktree of it at
`/data/projects/fes-quartus/runs/<commit>-<time>-<label>-<random>/src`. Each run gets its
own clean tree. It is a git checkout, not a `git archive`, because producers
ask git for their tree and revision. The command runs there from
`sources/misteross` under `quartus_jobs.py run`, with `QUARTUS_ROOTDIR` and
`FES_TOOLCHAIN_CACHE_ROOT` set for that host. `{run}` becomes the run
directory, which also holds `job.json`, `job.log` and `peak-rss.json`, and
`{cache}` becomes that host's toolchain cache. Output never goes to `/tmp`:
Powerboat's `/tmp` is a shared 32 GB tmpfs. Run directories are not deleted
automatically; prune old ones by hand.

## Identity

The lease lives in `scripts/quartus_tools.py`. That file is in
`TOOLCHAIN_INPUTS` for both design-v1 and design-v2, so editing it moves no
design identity (`BUILD_ID`). Of the files this change edits, it is the only
one any registered producer's closure reaches. Producers needed no edit,
because `locate_quartus`, which every registered Quartus producer already
calls, takes the lease.

The guard test pins five files it cannot or need not change, and checks
each pin:

- `scanout/audio_reference.py` is a design input of registered DE25 cores.
  It hands `quartus_sta` to a helper inside its producer's leased process.
- `link-proof/build.py` is bound by the committed DE25 combined-proof receipt,
  and `link-proof/zx81-standard/profile.py` is loaded only by it.
- `prototypes/de25_board_control/seal.py` starts only `quartus_pfg`, and
  `cores/fes-pc386/tools/pc386_execution.py` builds Quartus paths only to run
  `ldd` on them.

Run any of them standalone under `quartus_jobs.py run`.
