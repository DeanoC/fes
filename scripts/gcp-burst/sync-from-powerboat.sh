#!/usr/bin/env bash
# Run on powerboat after fes-gcp-burst has joined Tailscale (`fes-burst-finish`).
# Mirrors the exact Quartus Pro 26.3 + Lite 17.0.2 trees and toolchain cache so
# all quartus.lock and whole-tree DE25 digests match powerboat byte for byte,
# then builds pinned Verilator 5.054 once on fes-gcp-burst.
set -euo pipefail

HOST="${1:-fes-gcp-burst}"
REPO_ROOT="$(cd "$(dirname "$0")/../.." && pwd)"
LITE_SHA="71035cc10a244002d1b07bef128c7cd429f34ccd69b417c0a80f47c639d8ab93"
PRO_SHA="06c1bd805bc078d9636015c472e09a054160c405f3f06b7c555e7a4b6f7d3f14"

echo "==> Checking SSH connectivity to $HOST..."
ssh -o BatchMode=yes -o ConnectTimeout=10 "$HOST" true

cleanup() {
  ssh -o BatchMode=yes -o ConnectTimeout=10 "$HOST" 'rm -f /tmp/fes-keepawake' 2>/dev/null || true
}
trap cleanup EXIT

ssh -o BatchMode=yes "$HOST" 'touch /tmp/fes-keepawake'

echo "==> Syncing Quartus Pro 26.3 (/data/altera_pro/26.3/)..."
rsync -aHAX --numeric-ids --delete --info=progress2 \
  /data/altera_pro/26.3/ "$HOST:/data/altera_pro/26.3/"

echo "==> Syncing Quartus Lite 17.0.2 (~/intelFPGA_lite/17.0/)..."
rsync -aHAX --numeric-ids --delete --info=progress2 \
  "$HOME/intelFPGA_lite/17.0/" "$HOST:~/intelFPGA_lite/17.0/"

if [ -d "$HOME/fes/out/cache/misteross-toolchains" ]; then
  echo "==> Syncing misteross toolchain cache..."
  rsync -aHAX --info=progress2 \
    "$HOME/fes/out/cache/misteross-toolchains/" "$HOST:~/fes-toolchain-cache/"
fi

echo "==> Verifying locked tool SHA-256 digests on $HOST..."
ssh -o BatchMode=yes "$HOST" bash -s -- "$LITE_SHA" "$PRO_SHA" <<'VERIFY'
set -euo pipefail
LITE_SHA=$1
PRO_SHA=$2
printf '%s  %s\n' "$LITE_SHA" "$HOME/intelFPGA_lite/17.0/quartus/bin/quartus_sh" | sha256sum -c -
printf '%s  %s\n' "$PRO_SHA" "/data/altera_pro/26.3/quartus/bin/quartus_sh" | sha256sum -c -
echo "OK: both Lite 17.0.2 and Pro 26.3 digests match quartus.lock."
VERIFY

echo "==> Building pinned Verilator 5.054 on $HOST (/data/fes-verilator)..."
ssh -o BatchMode=yes "$HOST" 'bash -s -- /data/fes-verilator /data/fes-verilator-build' \
  < "$REPO_ROOT/scripts/ci_verilator.sh"

echo "==> Checking burst wake config and Quartus probe..."
python3 "$REPO_ROOT/sources/misteross/scripts/gcp_burst.py" status
python3 "$REPO_ROOT/sources/misteross/scripts/quartus_jobs.py" pick --edition pro --json
python3 "$REPO_ROOT/scripts/sim_jobs.py" status

echo ""
echo "Sync complete! Once you save ~/.altera.quartus/quartus2_lic.dat on $HOST,"
echo "fes-gcp-burst will handle Quartus Pro/Lite and Verilator overflow automatically."
