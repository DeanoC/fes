#!/usr/bin/env python3
"""Run fes.ramtest's Yosys step at one memory rate, without sealing.

The producer's own commands (scripts/build_fes_ramtest.py build_commands) with
its authenticated tools, for a caller-chosen rate and BUILD_ID. Run with the
tree's sources/misteross as the working directory.
"""
import argparse, hashlib, json, os, sys
from pathlib import Path

ap = argparse.ArgumentParser()
ap.add_argument("root")                      # sources/misteross of the tree
ap.add_argument("--mhz", type=int, required=True)
ap.add_argument("--build-id", default="0" * 32)
ap.add_argument("--out", required=True)      # directory for synth.json, relative to root
ap.add_argument("--cache-root", default="/home/deano/fes/out/cache/misteross-toolchains")
a = ap.parse_args()

root = Path(a.root).resolve()
sys.path.insert(0, str(root))
os.chdir(root)
os.environ.setdefault("FES_TOOLCHAIN_GPU_ROUTER", "HIP")

from scripts import build_fes_ramtest as ramtest
from scripts import fes_build_common as board
from scripts.functional_execution import FunctionalInvocation

tools = ramtest.authenticate_for(root, Path(a.cache_root))
identities = {n: t.identity for n, t in tools.items()}
inv = FunctionalInvocation(tools, 0)
paths = {n: tools[n].path for n in ("yosys", "nextpnr-mistral")}
out = Path(a.out)
(root / out).mkdir(parents=True, exist_ok=True)
cmd = ramtest.build_commands(root, a.build_id, paths, memory_mhz=a.mhz, output=out)[0]
try:
    board._run_tool(cmd, root, root / out / "yosys.log",
                    output_relative=out, env=inv.env, audit_source_root=root)
finally:
    inv.close()
data = (root / out / "synth.json").read_bytes()
print(json.dumps({
    "tree_head": os.popen("git rev-parse HEAD").read().strip(),
    "tree_dirty": os.popen("git status --porcelain -- .").read().strip() != "",
    "mhz": a.mhz, "build_id": a.build_id, "tools": identities,
    "synth_json_sha256": hashlib.sha256(data).hexdigest(),
}, indent=2))
