import hashlib, json, subprocess, sys, urllib.request
api, kit, dest = sys.argv[1:]
def get(url):
    with urllib.request.urlopen(url, timeout=15) as r:
        return json.load(r)
health = get(api + "/api/v1/health")
agent_health = json.loads(subprocess.check_output(["/home/deano/lander-hilq/kits/kssh", kit, 'T=$(grep "^token" /media/fat/fogcast/agent.toml | cut -d= -f2 | xargs); curl -fsS -H "Authorization: Bearer $T" http://127.0.0.1:8182/v1/health'], text=True, timeout=20))
agent_status = json.loads(subprocess.check_output(["/home/deano/lander-hilq/kits/kssh", kit, 'T=$(grep "^token" /media/fat/fogcast/agent.toml | cut -d= -f2 | xargs); curl -fsS -H "Authorization: Bearer $T" http://127.0.0.1:8182/v1/status'], text=True, timeout=20))
lease = json.loads(subprocess.check_output(["/home/deano/lander-hilq/kits/kssh", kit, 'T=$(grep "^token" /media/fat/fogcast/agent.toml | cut -d= -f2 | xargs); curl -fsS -H "Authorization: Bearer $T" http://127.0.0.1:8182/v1/kit/lease'], text=True, timeout=20))
native = subprocess.check_output(["/home/deano/lander-hilq/kits/kssh", kit, "printf 'boot_id='; cat /proc/sys/kernel/random/boot_id; printf '\\nkernel='; uname -r; printf '\\nmac='; cat /sys/class/net/eth0/address; printf '\\nmounts\\n'; awk '$2==\"/\" || $2==\"/media/fat\" || $2==\"/run/fogcast/fesdata3\"' /proc/mounts"], text=True, timeout=20)
conn = (health.get("target") or {}).get("connection") or {}
serial = "TRWU8J8G" if kit == "D25" and native.split("mac=", 1)[-1].splitlines()[0] == "02:8e:2a:b1:d3:bd" else ""
raw = {"kit": "de25-j8g", "serial": serial, "target_id": conn.get("target_id"), "boot_id": conn.get("boot_id"), "host_health": health, "agent_health": agent_health, "agent_status": agent_status, "lease": lease, "native_readonly": native, "native_sha256": hashlib.sha256(native.encode()).hexdigest()}
open(dest, "w").write(json.dumps(raw, indent=2, sort_keys=True) + "\n")
if not serial or raw["target_id"] != "e2a51a4f-bae2-4041-a4e4-51f6774d4e45":
    raise SystemExit("J8G identity mismatch")
