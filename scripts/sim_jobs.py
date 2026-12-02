#!/usr/bin/env python3
"""Run pushed-commit Verilator simulations on local or cloud burst hosts.

    sim_jobs.py status
        Show each host's available RAM, CPU load and held Quartus slots.

    sim_jobs.py pick [--no-burst] [--json]
        Choose a host for simulations: idle local hosts first, spilling to
        `fes-gcp-burst` when local hosts are loaded or running Quartus.

    sim_jobs.py remote [--host auto|HOST] [--commit REV] [--core CORE...]
                       [--tier smoke|full] [--jobs N] [--no-burst]
                       [--cap-minutes M] [-- TARGET...]
        Check a pushed commit out cleanly into detached worktrees under
        /data/projects/fes-sim on the chosen host, ensure pinned Verilator
        5.054 is built under /data/fes-verilator, and run the targets in
        parallel. Wakes `fes-gcp-burst` automatically when local hosts are
        busy and ~/.config/fes/gcp-burst.toml (or /etc/fes/gcp-burst.toml)
        is present.
"""
from __future__ import annotations

import argparse
from datetime import datetime, timezone
import json
import math
import os
from pathlib import Path
import re
import shlex
import socket
import subprocess
import sys
import time

REPO = Path(__file__).resolve().parents[1]
MISTEROSS_SCRIPTS = REPO / "sources" / "misteross" / "scripts"
for path in (str(REPO), str(MISTEROSS_SCRIPTS)):
    if path not in sys.path:
        sys.path.insert(0, path)

from scripts import ci_simulations  # noqa: E402
import gcp_burst  # noqa: E402

LOCAL_HOSTS = ("powerboat", "chip-30x0-ai-dev")
BURST_HOSTS = ("fes-gcp-burst",)
HOSTS = LOCAL_HOSTS + BURST_HOSTS
TOOLCHAIN_CACHES = {
    "powerboat": "~/fes/out/cache/misteross-toolchains",
    "chip-30x0-ai-dev": "~/fes-toolchain-cache",
    "fes-gcp-burst": "~/fes-toolchain-cache",
}
SIM_PROJECTS = "/data/projects/fes-sim"
VERILATOR_INSTALL = "/data/fes-verilator"
VERILATOR_BUILD = "/data/fes-verilator-build"
SSH = ("ssh", "-o", "BatchMode=yes", "-o", "ConnectTimeout=10", "-o", "ServerAliveInterval=30")
MIN_FREE_GIB = 30
MIN_SIM_RAM_GIB = 8
MIN_SHARED_RAM_GIB = 16
DEFAULT_CAP_MINUTES = 120.0
REPROBE_SECONDS = 30
TARGET_RE = re.compile(r"^[A-Za-z0-9][A-Za-z0-9_.-]*$")

# Non-contending host probe (stdlib only): available RAM, 1m load, CPU count,
# and active Quartus flock count from /proc/locks.
PROBE = r"""
import glob, json, os
def key(path):
    try: s = os.stat(path)
    except OSError: return None
    return "%02x:%02x:%d" % (os.major(s.st_dev), os.minor(s.st_dev), s.st_ino)
held = set()
try:
    for line in open("/proc/locks"):
        f = line.split()
        if len(f) >= 6 and f[1] == "FLOCK" and f[3] == "WRITE":
            held.add(f[5])
except OSError:
    pass
locks = sorted(set(glob.glob("/tmp/fes-quartus-*.lock") + glob.glob("/tmp/lander-quartus-*.lock")))
held_locks = [p for p in locks if key(p) in held]
mem = {l.split(":")[0]: int(l.split()[1]) for l in open("/proc/meminfo")}
print(json.dumps({
    "available_kib": mem["MemAvailable"],
    "load_1m": round(os.getloadavg()[0], 2),
    "cpus": os.cpu_count() or 1,
    "held_quartus_slots": len(held_locks),
    "home": os.path.expanduser("~"),
}))
"""


def local_host() -> str:
    return socket.gethostname()


def active_burst_hosts() -> tuple[str, ...]:
    env_enabled = os.environ.get("FES_SIM_BURST", "").strip().lower() in ("1", "true", "yes")
    return tuple(host for host in BURST_HOSTS if env_enabled or gcp_burst.configured_for_host(host) is not None)


def probe(host: str, timeout: float = 30) -> dict:
    command = [sys.executable, "-"] if host == local_host() else [*SSH, host, "python3 -"]
    try:
        result = subprocess.run(command, input=PROBE, capture_output=True, text=True, timeout=max(timeout, 1))
        if result.returncode:
            return {"host": host, "error": (result.stderr or result.stdout).strip()[-300:] or f"exit {result.returncode}"}
        data = json.loads(result.stdout)
        required = {"available_kib", "load_1m", "cpus", "held_quartus_slots", "home"}
        if not isinstance(data, dict) or not required <= set(data):
            raise ValueError("probe answer missing required fields")
    except (subprocess.TimeoutExpired, OSError, ValueError) as error:
        return {"host": host, "error": f"probe failed: {error}"[:300]}
    data["host"] = host
    return data


def is_clean_ready(p: dict) -> bool:
    """True when host has ample RAM, moderate load, and (if local) no active Quartus job."""
    if "error" in p:
        return False
    gib = 1024 ** 2
    if p["available_kib"] < MIN_SIM_RAM_GIB * gib:
        return False
    cpus = max(int(p.get("cpus", 1)), 1)
    if p["host"] in LOCAL_HOSTS:
        return p.get("held_quartus_slots", 0) == 0 and float(p.get("load_1m", 0)) < max(2.0, cpus * 0.65)
    return float(p.get("load_1m", 0)) < max(2.0, cpus * 0.85)


def can_share_local(p: dict) -> bool:
    """Fallback readiness on a local host when no burst host is available."""
    if "error" in p:
        return False
    gib = 1024 ** 2
    return p["available_kib"] >= MIN_SHARED_RAM_GIB * gib


def _rank_sim_host(p: dict) -> tuple:
    is_local = p["host"] in LOCAL_HOSTS
    clean = is_clean_ready(p)
    cpus = max(int(p.get("cpus", 1)), 1)
    headroom = cpus - float(p.get("load_1m", 0))
    return (clean, is_local, headroom, p.get("available_kib", 0))


def pick(*, timeout: float = 30, allow_burst: bool = True) -> tuple[str | None, list[dict], bool]:
    """Return (host, probes, clean_ready). Prefers clean local hosts first,
    spills to configured burst hosts when local hosts are busy."""
    probes = [probe(host, timeout=timeout / len(LOCAL_HOSTS)) for host in LOCAL_HOSTS]
    clean_local = [p for p in probes if is_clean_ready(p)]
    if clean_local:
        best = max(clean_local, key=_rank_sim_host)
        return best["host"], probes, True

    if allow_burst:
        burst = active_burst_hosts()
        if burst:
            burst_timeout = min(10.0, max(timeout / len(burst), 1.0))
            probes.extend(probe(host, timeout=burst_timeout) for host in burst)

    usable = [p for p in probes if "error" not in p]
    if not usable:
        return None, probes, False

    best = max(usable, key=_rank_sim_host)
    return best["host"], probes, is_clean_ready(best)


def expand_targets(cores: list[str], explicit: list[str], tier: str = "full") -> list[str]:
    targets: list[str] = []
    if cores:
        matrix = ci_simulations.simulation_matrix(cores, tier=tier)
        for item in matrix["include"]:
            for name in item["target"].split():
                if name not in targets:
                    targets.append(name)
    for name in explicit:
        for part in name.split():
            if part not in targets:
                targets.append(part)
    if not targets:
        raise SystemExit("sim_jobs: pass --core CORE... and/or make targets after --")
    for target in targets:
        if not TARGET_RE.fullmatch(target):
            raise SystemExit(f"sim_jobs: invalid simulation target name {target!r}")
    return targets


def resolve_pushed(revision: str) -> str:
    commit = subprocess.check_output(["git", "-C", str(REPO), "rev-parse", "--verify", revision + "^{commit}"],
                                     text=True).strip()
    remote_ref = subprocess.run(["git", "-C", str(REPO), "branch", "-r", "--contains", commit, "--list", "origin/*"],
                                capture_output=True, text=True)
    if remote_ref.returncode or not remote_ref.stdout.strip():
        raise SystemExit(f"{commit} is on no origin branch; push it to origin first "
                         "(remote simulations build pushed commits only)")
    return commit


def url_has_credentials(url: str) -> bool:
    return re.match(r"https?://([^/]*)@", url) is not None


def _wake_burst_host(host: str, deadline: float) -> bool:
    config = gcp_burst.configured_for_host(host)
    if config is None:
        return False
    try:
        outcome = gcp_burst.ensure_awake(config, deadline=deadline)
    except gcp_burst.BurstError as error:
        print(f"sim_jobs: could not wake burst host {host}: {error}", file=sys.stderr, flush=True)
        return False
    verb = "woke" if outcome.get("started") else "reached"
    print(f"sim_jobs: {verb} burst host {host} in {outcome['elapsed_seconds']}s",
          file=sys.stderr, flush=True)
    return True


def remote_script(*, commit: str, host: str, home: str, targets: list[str],
                  origin: str, stamp: str, jobs: int, cap_minutes: float) -> tuple[str, str]:
    run_id = f"{commit[:12]}-{stamp}-{os.urandom(3).hex()}"
    run_dir = f"{SIM_PROJECTS}/runs/{run_id}"
    mirror = f"{SIM_PROJECTS}/mirror.git"
    expand = lambda p: home + p[1:] if p.startswith("~") else p  # noqa: E731
    cache = expand(TOOLCHAIN_CACHES.get(host, "~/fes-toolchain-cache"))
    cap_seconds = max(int(cap_minutes * 60), 60)
    q = shlex.quote
    target_array = " ".join(q(t) for t in targets)
    script = "\n".join([
        "set -euo pipefail",
        f"mkdir -p {q(SIM_PROJECTS)}/runs",
        f"free=$(df --output=avail -BG {q(SIM_PROJECTS)} | tail -1 | tr -dc 0-9)",
        f'[ "$free" -ge {MIN_FREE_GIB} ] || {{ echo "sim_jobs: refusing: {SIM_PROJECTS} has ${{free}}G free, '
        f'under {MIN_FREE_GIB}G" >&2; exit 75; }}',
        f"mkdir {q(run_dir)}",
        f"TARGETS=({target_array})",
        f"exec 9>>{q(SIM_PROJECTS)}/.mirror.lock",
        "flock 9",
        f"[ -d {q(mirror)} ] || git clone -q --bare --filter=blob:none {q(origin)} {q(mirror)}",
        f"git -C {q(mirror)} remote set-url origin {q(origin)}",
        f"git -C {q(mirror)} fetch -q origin {q(commit)}",
        'for t in "${TARGETS[@]}"; do',
        f'  git -C {q(mirror)} worktree add -q --detach {q(run_dir)}/"$t" {q(commit)}',
        "done",
        "flock -u 9",
        "cleanup() {",
        f"  exec 8>>{q(SIM_PROJECTS)}/.mirror.lock",
        "  flock 8",
        '  for t in "${TARGETS[@]}"; do',
        f'    git -C {q(mirror)} worktree remove --force {q(run_dir)}/"$t" 2>/dev/null || true',
        "  done",
        f"  git -C {q(mirror)} worktree prune 2>/dev/null || true",
        "  flock -u 8",
        "}",
        "trap cleanup EXIT",
        # Ensure pinned Verilator 5.054 is installed once under /data/fes-verilator.
        f"exec 7>>{q(SIM_PROJECTS)}/.verilator.lock",
        "flock 7",
        f'FIRST_WT={q(run_dir)}/"${{TARGETS[0]}}"',
        f'bash "$FIRST_WT/scripts/ci_verilator.sh" {q(VERILATOR_INSTALL)} {q(VERILATOR_BUILD)}',
        "flock -u 7",
        f"export PATH={q(VERILATOR_INSTALL)}/bin:$PATH",
        f"export VERILATOR_ROOT={q(VERILATOR_INSTALL)}/share/verilator",
        f"export FES_TOOLCHAIN_CACHE_ROOT={q(cache)}",
        f"export SIM_RUN_DIR={q(run_dir)}",
        f"export SIM_CAP_SECONDS={cap_seconds}",
        f"export SIM_VERILATOR={q(VERILATOR_INSTALL)}/bin/verilator",
        f'printf "%s\\n" "${{TARGETS[@]}}" | xargs -P {int(jobs)} -I{{}} bash -c \'',
        '  set -o pipefail',
        '  t="$1"',
        '  echo ">>> starting $t" >&2',
        '  if timeout --signal=TERM --kill-after=30 "$SIM_CAP_SECONDS" '
        'make -C "$SIM_RUN_DIR/$t/sources/misteross" VERILATOR="$SIM_VERILATOR" "$t" > "$SIM_RUN_DIR/$t.log" 2>&1; then',
        '    echo "<<< PASS $t" >&2',
        '  else',
        '    rc=$?',
        '    echo "<<< FAIL $t (exit $rc, last 40 lines):" >&2',
        '    tail -n 40 "$SIM_RUN_DIR/$t.log" >&2',
        '    exit "$rc"',
        '  fi',
        "' _ {}",
    ])
    return script, run_dir


def _select_host(asked: str, deadline: float, *, allow_burst: bool = True) -> tuple[str, list[dict]]:
    woke: set[str] = set()
    while True:
        left = max(deadline - time.monotonic(), 1.0)
        if asked == "auto":
            host, probes, clean = pick(timeout=min(30.0, left), allow_burst=allow_burst)
            if clean and host is not None:
                return host, probes
            if allow_burst:
                for bhost in active_burst_hosts():
                    if bhost in woke:
                        continue
                    bprobe = next((p for p in probes if p["host"] == bhost), None)
                    if bprobe is not None and "error" not in bprobe:
                        continue
                    woke.add(bhost)
                    if _wake_burst_host(bhost, deadline):
                        refreshed = probe(bhost, timeout=min(30.0, max(deadline - time.monotonic(), 1.0)))
                        probes = [p for p in probes if p["host"] != bhost] + [refreshed]
                        if is_clean_ready(refreshed):
                            return bhost, probes
            # No clean host and burst is unavailable or busy: fall back to a local
            # host with >= 16 GiB free RAM rather than stalling indefinitely.
            fallback = [p for p in probes if p["host"] in LOCAL_HOSTS and can_share_local(p)]
            if fallback:
                best = max(fallback, key=_rank_sim_host)
                return best["host"], probes
        else:
            probes = [probe(asked, timeout=min(30.0, left))]
            if "error" in probes[0] and asked in BURST_HOSTS and asked not in woke:
                woke.add(asked)
                if _wake_burst_host(asked, deadline):
                    probes = [probe(asked, timeout=min(30.0, max(deadline - time.monotonic(), 1.0)))]
            if "error" not in probes[0] and probes[0]["available_kib"] >= MIN_SIM_RAM_GIB * 1024 ** 2:
                return asked, probes

        if all("error" in p for p in probes):
            raise SystemExit("sim_jobs: no build host answered: " + "; ".join(p["error"] for p in probes))
        if time.monotonic() >= deadline:
            raise SystemExit("sim_jobs: time cap reached waiting for a simulation host")
        print(f"sim_jobs: no simulation host has enough headroom; probing again in {REPROBE_SECONDS} s",
              file=sys.stderr, flush=True)
        time.sleep(max(0.0, min(REPROBE_SECONDS, deadline - time.monotonic())))


def remote(host: str, revision: str, cores: list[str], explicit_targets: list[str], *,
           tier: str = "full", jobs: int | None = None, cap_minutes: float = DEFAULT_CAP_MINUTES,
           allow_burst: bool = True) -> int:
    if host != "auto" and host not in HOSTS:
        raise SystemExit(f"unknown simulation host {host!r}; one of {', '.join(HOSTS)}")
    targets = expand_targets(cores, explicit_targets, tier=tier)
    commit = resolve_pushed(revision)
    origin = subprocess.check_output(["git", "-C", str(REPO), "remote", "get-url", "origin"], text=True).strip()
    if url_has_credentials(origin):
        raise SystemExit("origin's URL carries credentials; give remote hosts a plain URL")
    deadline = time.monotonic() + cap_minutes * 60
    selected_host, probes = _select_host(host, deadline, allow_burst=allow_burst)
    chosen = next(p for p in probes if p["host"] == selected_host)
    cpus = max(int(chosen.get("cpus", 2)), 1)
    parallel = jobs if jobs is not None else min(len(targets), max(1, cpus // 2))
    stamp = datetime.now(timezone.utc).strftime("%Y%m%dT%H%M%SZ")
    remaining = max((deadline - time.monotonic()) / 60.0, 1.0)
    script, run_dir = remote_script(
        commit=commit, host=selected_host, home=chosen["home"], targets=targets,
        origin=origin, stamp=stamp, jobs=parallel, cap_minutes=remaining,
    )
    print(f"sim_jobs: running {len(targets)} target(s) on {selected_host} (-P {parallel}, {run_dir})",
          file=sys.stderr, flush=True)
    target_cmd = ["bash", "-s"] if selected_host == local_host() else [*SSH, selected_host, "bash -s"]
    result = subprocess.run(target_cmd, input=script + "\n", text=True, check=False)
    print(f"sim_jobs: {selected_host}:{run_dir} (exit {result.returncode})", file=sys.stderr)
    return result.returncode


def status() -> int:
    hosts = LOCAL_HOSTS + active_burst_hosts()
    for host in hosts:
        p = probe(host, timeout=10)
        if "error" in p:
            print(f"{host}: offline/error ({p['error']})")
            continue
        gib = p["available_kib"] // (1024 ** 2)
        state = "ready" if is_clean_ready(p) else "busy"
        print(f"{host}: {state} ({gib} GiB free, load {p['load_1m']}/{p['cpus']} CPUs, "
              f"{p['held_quartus_slots']} Quartus slot(s))")
    return 0


def _positive_float(text: str) -> float:
    value = float(text)
    if not math.isfinite(value) or value <= 0:
        raise argparse.ArgumentTypeError(f"must be a finite positive number, not {text}")
    return value


def _positive_int(text: str) -> int:
    value = int(text)
    if value <= 0:
        raise argparse.ArgumentTypeError(f"must be positive, not {text}")
    return value


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    sub = parser.add_subparsers(dest="action", required=True)
    sub.add_parser("status", help="probe simulation hosts")
    p_pick = sub.add_parser("pick", help="choose a simulation host")
    p_pick.add_argument("--no-burst", action="store_true", help="probe local hosts only")
    p_pick.add_argument("--json", action="store_true")
    p_rem = sub.add_parser("remote", help="run Verilator targets on a build host")
    p_rem.add_argument("--host", default="auto")
    p_rem.add_argument("--commit", default="HEAD")
    p_rem.add_argument("--core", nargs="+", default=[], help="core family names from scripts/ci_simulations.py")
    p_rem.add_argument("--tier", choices=ci_simulations.TIERS, default="full")
    p_rem.add_argument("--jobs", type=_positive_int, default=None, help="parallel targets on the chosen host")
    p_rem.add_argument("--cap-minutes", type=_positive_float, default=DEFAULT_CAP_MINUTES)
    p_rem.add_argument("--no-burst", action="store_true", help="do not wake or spill to fes-gcp-burst")
    p_rem.add_argument("targets", nargs=argparse.REMAINDER)

    args = parser.parse_args(argv)
    if args.action == "status":
        return status()
    if args.action == "pick":
        host, probes, ready = pick(allow_burst=not args.no_burst)
        if host is None and not args.json:
            raise SystemExit("no simulation host answered: " + "; ".join(p["error"] for p in probes))
        print(json.dumps({"host": host, "ready": ready, "probes": probes}, indent=2) if args.json
              else host + ("" if ready else " (busy: remote would wake burst or share local)"))
        return 0
    explicit = list(args.targets)
    if explicit[:1] == ["--"]:
        explicit = explicit[1:]
    return remote(
        args.host, args.commit, args.core, explicit,
        tier=args.tier, jobs=args.jobs, cap_minutes=args.cap_minutes,
        allow_burst=not args.no_burst,
    )


if __name__ == "__main__":
    raise SystemExit(main())
