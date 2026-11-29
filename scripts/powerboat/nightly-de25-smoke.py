#!/usr/bin/env python3
"""Record software under the D25 claim and apply registered nightly checks."""
import os
from pathlib import Path
import subprocess
import sys


out = Path(os.environ["C_OUT"])
if os.environ.get("C_KIT") != "D25":
    raise SystemExit("DE25 nightly adapter requires C_KIT=D25")

# Match the DE10 receipt: capture both installed software and the binaries
# currently running under the claim. The D25 runner has already installed and
# activated the exact-head software bundle before it starts package smoke.
probe = r"""
set -e
cd /usr/sbin
for name in fes-kit-data fes-kit-software fogcast-kit fogcast-tenfoot mister-agent mister-runtime; do
    sha256sum "$name"
done
for name in fogcast-tenfoot mister-runtime; do
    set -- $(pidof "$name")
    [ "$#" -eq 1 ]
    sha256sum "/proc/$1/exe" | sed "s| .*| active-$name|"
done
tr '\000' '\n' < "/proc/$(pidof mister-runtime)/cmdline" | tail -n 3
"""
software = subprocess.run([Path.home() / "lander-hilq/kits/kssh", "D25", probe],
                          capture_output=True)
if software.returncode:
    sys.stderr.buffer.write(software.stderr)
    raise SystemExit("could not record software running under the D25 claim")
(out / "release-software.txt").write_bytes(software.stdout)

if not os.environ.get("FES_NIGHTLY_CORE"):
    raise SystemExit("FES_NIGHTLY_CORE is required")
if os.environ["FES_NIGHTLY_CORE"] == "fes.menu":
    # The D25 runner's menu lifecycle remains the primary acceptance. Recheck
    # its loaded package and visible idle MENU with the shared menu adapter.
    env = dict(os.environ)
    env.setdefault("C_API", "http://127.0.0.1:19789")
    env.setdefault("C_VID", "/dev/v4l/by-id/fes-ms2109-hil")
    subprocess.run([sys.executable, Path(__file__).with_name("nightly-menu-smoke.py")],
                   env=env, check=True)
checker = os.environ.get("FES_NIGHTLY_CHECKER")
if checker:
    frames = sorted((out / "fr").glob("05-boot-*.png"))
    frames.extend(out / "fr" / name for name in ("10-core.png", "11-core.png"))
    subprocess.run([sys.executable, checker, "--output", out / "hil-check.json", *frames], check=True)
