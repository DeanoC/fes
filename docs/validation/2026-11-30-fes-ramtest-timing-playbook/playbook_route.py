#!/usr/bin/env python3
"""Route one frozen fes.ramtest synth.json across a playbook stage.

Each job is the producer's own nextpnr argv (from qor-ranking.json) with the
seed, timing weight, criticality exponent and fork flags replaced. Every job
holds its own gpu-run lease (two at most for this owner). One JSON line per
run goes to runs.jsonl: argv, env, seed, weight, critexp, flags, GPU,
per-clock fmax, route seconds. routed.json is deleted after parsing to save
disk; core.rbf, timing.json and route.log are kept.

usage: playbook_route.py BUILD_DIR OUT_DIR STAGE JOBS...
  JOBS are seed:weight:critexp[:flag+flag]
"""
import hashlib, json, os, subprocess, sys, threading, time
from pathlib import Path

build, out, stage = Path(sys.argv[1]).resolve(), Path(sys.argv[2]).resolve(), sys.argv[3]
jobs = sys.argv[4:]
ranking = json.loads((build / "qor-ranking.json").read_text())
base = ranking["ranking"][0]
base_argv, base_env = list(base["argv"]), dict(base["environment"])
synth = build / "synth.json"
synth_sha = hashlib.sha256(synth.read_bytes()).hexdigest()
log = Path(__file__).resolve().parent / "runs.jsonl"
lock = threading.Lock()
sha = subprocess.run(["git", "-C", str(Path(__file__).parent), "rev-parse", "HEAD"],
                     capture_output=True, text=True).stdout.strip()

def argv_for(seed, weight, critexp, flags, run):
    a, i, outv = [], 0, []
    while i < len(base_argv):
        t = base_argv[i]
        repl = {"--seed": str(seed), "--placer-heap-timingweight": str(weight),
                "--placer-heap-critexp": str(critexp), "--report": str(run / "timing.json"),
                "--write": str(run / "routed.json"), "--rbf": str(run / "core.rbf"),
                "--gpu-device": "$GPU_RUN_DEVICE"}
        if t in repl:
            a += [t, repl[t]]; i += 2; continue
        a.append(t); i += 1
    return a + [f"--{f}" for f in flags]

def run_job(spec):
    parts = spec.split(":")
    seed, weight, critexp = int(parts[0]), int(parts[1]), int(parts[2])
    flags = parts[3].split("+") if len(parts) > 3 and parts[3] else []
    name = f"s{seed}-w{weight}-c{critexp}" + ("-" + "-".join(flags) if flags else "")
    run = out / name
    run.mkdir(parents=True, exist_ok=True)
    argv = argv_for(seed, weight, critexp, flags, run)
    home = run / "home"; home.mkdir(exist_ok=True)
    env = dict(base_env, HOME=str(home), GPU_LEASE_MAX_PER_OWNER="2", NEXTPNR_REQUIRE_GPU="1")
    shell = " ".join(f'"{x}"' if x != "$GPU_RUN_DEVICE" else '"$GPU_RUN_DEVICE"' for x in argv)
    cmd = ["/home/deano/bin/gpu-run", "--owner", "deano-ramtest-playbook", "--gpus", "1",
           "--label", f"ramtest-playbook-{name}", "--", "/bin/bash", "-c",
           f'echo "GPU_IDS=$FES_GPU_IDS DEV=$GPU_RUN_DEVICE" >&2; exec {shell} > "{run}/route.log" 2>&1']
    t0 = time.time()
    p = subprocess.run(cmd, env=env, capture_output=True, text=True)
    secs = round(time.time() - t0)
    gpu = next((l for l in p.stderr.splitlines() if l.startswith("GPU_IDS=")), "")
    fmax, util = {}, None
    try:
        tj = json.loads((run / "timing.json").read_text())
        fmax = {k: {"achieved_mhz": round(v["achieved"], 2), "target_mhz": round(v["constraint"], 2),
                    "result": "PASS" if v["achieved"] >= v["constraint"] else "FAIL"}
                for k, v in tj["fmax"].items()}
    except Exception as e:
        fmax = {"error": repr(e)}
    (run / "routed.json").unlink(missing_ok=True)
    ok = bool(fmax) and "error" not in fmax and all(v["result"] == "PASS" for v in fmax.values())
    row = {"stage": stage, "core": "fes.ramtest", "rate_mhz": 100, "fes_sha": sha,
           "synth_json_sha256": synth_sha, "toolchain_slot": "nextpnr bec82e36 fc69ccf7",
           "seed": seed, "timing_weight": weight, "critexp": critexp, "flags": flags,
           "argv": argv, "env": {k: v for k, v in env.items() if k != "HOME"} | {"HOME": "<private>"},
           "gpu": gpu, "backend": "HIP", "host": "powerboat",
           "contended": False, "contended_note": "exclusive gpu-run lease on the device",
           "exit": p.returncode, "fmax": fmax, "result": "pass" if ok else "fail",
           "wall_seconds_incl_queue": secs}
    with lock:
        with log.open("a") as f:
            f.write(json.dumps(row, sort_keys=True) + "\n")
        r = fmax.get("ram_clock.clocks[0]", {}).get("achieved_mhz")
        print(f"{name}: exit {p.returncode} ram {r} {row['result']} {secs}s {gpu}", flush=True)

queue = list(jobs)
def worker():
    while True:
        with lock:
            if not queue: return
            j = queue.pop(0)
        run_job(j)
ts = [threading.Thread(target=worker) for _ in range(2)]
for t in ts: t.start()
for t in ts: t.join()
