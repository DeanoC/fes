#!/usr/bin/env python3
"""Build native Go and verify QEMU boot, real catalog, input and FAT32 persistence.

No dependencies are downloaded. Tenfoot uses a private local FogCast host and
synthetic .sfc catalog files, a regular-file FAT32 disk, virtio networking,
ramfb display and an xHCI USB keyboard (or explicit UART diagnostic input). No physical device is opened.
"""
import argparse
import contextlib
from datetime import datetime, timedelta, timezone
import fcntl
import hashlib
import http.server
import importlib.util
import json
import os
from pathlib import Path
import re
import secrets
import shutil
import socket
import struct
import subprocess
import sys
import time
import threading
from urllib.error import HTTPError
from urllib.parse import urlparse, unquote
from urllib.error import HTTPError
from urllib.request import Request, urlopen

from host_support import Guest, LocalDNSServer, LocalSNTPServer, frames, network_catalog

APP = Path(__file__).resolve().parent
ROOT = APP.parents[2]
sys.path.insert(0, str(APP.parent))
from experiment import require_experiment
LAYOUT_NEXT = {"grid": "shelf", "shelf": "list", "list": "grid"}


def sha(path):
    with path.open("rb") as stream:
        return hashlib.file_digest(stream, "sha256").hexdigest()


def _free_tcp_port():
    with socket.socket(socket.AF_INET, socket.SOCK_STREAM) as sock:
        sock.bind(("127.0.0.1", 0))
        return sock.getsockname()[1]


def _prepare_tenfoot_packages(root):
    producer = root / "sources/misteross/scripts/core_package.py"
    spec = importlib.util.spec_from_file_location("fes_tenfoot_package_headers", producer)
    module = importlib.util.module_from_spec(spec)
    sys.modules[spec.name] = module
    spec.loader.exec_module(module)
    base = root / "sources/FogCast/corepackage/testdata/core-bundle-v2"
    index = base / "cases.json"
    cases = {case["name"]: case for case in json.loads(index.read_text())}
    sources = {producer, root / "sources/misteross/scripts/rfc3986_validator.py", index}
    archives = []
    for case_name in ("valid-basic", "valid-semver-prerelease-build"):
        case = cases[case_name]
        manifest_path = base / case["manifest"]
        payload_path = base / case["payload"]
        sources.update((manifest_path, payload_path))
        manifest = manifest_path.read_bytes()
        payload = payload_path.read_bytes()
        archive = bytearray()
        for member_name, body in (("manifest.toml", manifest), ("core.rbf", payload)):
            archive.extend(module._ustar_header(member_name, len(body)))
            archive.extend(body)
            archive.extend(b"\0" * (-len(body) % 512))
        archive.extend(b"\0" * 1024)
        archives.append((case_name, case["package_id"], bytes(archive)))
    return archives, sources


def objects(stream):
    decoder = json.JSONDecoder()
    position = 0
    while position < len(stream):
        while position < len(stream) and stream[position].isspace():
            position += 1
        if position == len(stream):
            break
        value, position = decoder.raw_decode(stream, position)
        yield value


def stop(process):
    if process is not None and process.poll() is None:
        process.terminate()
        try:
            process.wait(timeout=3)
        except subprocess.TimeoutExpired:
            process.kill()
            process.wait()


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("program", choices=("probe", "mapcheck", "fabric", "packages", "admission", "play", "tenfoot", "storage", "sdwrite", "sdfile", "keyboard", "network", "programfetch", "display", "fpga", "sdpackages", "hpsio", "usbcheck", "fpgaload"))
    parser.add_argument("--export-root",type=Path,help="private Nano export root containing FES/CORESEL.JSN and FES/UI.JSON (programfetch only)")
    parser.add_argument("--program-id",help="catalogue ID from the selected export (programfetch only)")
    parser.add_argument("--compiler", required=True, type=Path)
    parser.add_argument("--qemu", type=Path)
    parser.add_argument("--board", choices=("qemu", "de25-nano"), default="qemu")
    parser.add_argument("--arm64-features", action="store_true",
                        help="opt-in EL1 system-register CPU feature discovery for the pinned Nano compiler; no ISA flags are forced")
    parser.add_argument("--profile", type=Path, help="required firmware handoff JSON for Nano cross-build")
    parser.add_argument("--package-id", help="independently expected package ID for the Nano sdpackages diagnostic")
    parser.add_argument("--sd-write-plan", type=Path, help="independently bound spare-card plan; Nano sdwrite or sdfile only")
    parser.add_argument("--writable-storage-plan",type=Path,help="trusted card/recovery plan for the selected native Tenfoot installer")
    parser.add_argument("--sd-transfer-clock", type=int, choices=(25000000, 50000000), default=0,
                        help="opt in to 25 MHz or 50 MHz data transfers for bound Nano sdfile or writable native Tenfoot")
    parser.add_argument("--sd-bus-width", type=int, choices=(1, 4), default=1,
                        help="opt in to 4-bit SD bus width on Nano fpgaload (default 1)")
    parser.add_argument("--sd-multi-block", action="store_true",
                        help="opt in to CMD18/CMD25 multi-sector SD transfers on Nano fpgaload")
    parser.add_argument("--sd-cmd23", action="store_true",
                        help="opt in to CMD23 pre-defined block count on Nano fpgaload (requires --sd-multi-block)")
    parser.add_argument("--sd-adma2", action="store_true",
                        help="opt in to SDHCI ADMA2 DMA transfers on Nano fpgaload (requires EL3 SMMU SD-DMA bypass)")
    parser.add_argument("--sd-scratch-inspect", action="store_true", help="read-only candidate plan discovery; Nano storage diagnostic only")
    parser.add_argument("--hps-first-project", type=Path, help="sealed HPS-first project for the Nano context diagnostics")
    parser.add_argument("--shared-core-shell", action="store_true", help="opt-in fixed upload shell for trusted SD packages")
    parser.add_argument("--c64-build", type=Path, help="native C64 FPGA producer build with its signoff fit")
    parser.add_argument("--c64-package", type=Path, help="sealed native C64 archive")
    parser.add_argument("--c64-rom", type=Path, help="36 KiB C64 firmware bundle")
    parser.add_argument("--c64-d64", type=Path, help="optional read-only 35-track D64")
    parser.add_argument("--spectrum48-build", type=Path, help="native Spectrum FPGA producer build with its signoff fit")
    parser.add_argument("--spectrum48-package", type=Path, help="sealed native Spectrum companion archive")
    parser.add_argument("--spectrum48-rom", type=Path, help="16 KiB ROM for the native Spectrum companion")
    parser.add_argument("--spectrum48-tape", type=Path, help="optional tape file for the Spectrum SD catalogue")
    parser.add_argument("--menu-project", type=Path, help="separately sealed menu companion for selected Nano computer programs")
    parser.add_argument("--usb-input", choices=("boot-keyboard", "gamepad"), help="explicit input protocol for the Nano usbcheck diagnostic")
    parser.add_argument("--shared-usb-input", choices=("boot-keyboard", "gamepad", "multi"), help="retain owned USB with selected serial Tenfoot/core/SD transitions")
    parser.add_argument("--tenfoot-uart-only", action="store_true", help="use UART input with the matched native Tenfoot profile while leaving USB unclaimed")
    parser.add_argument("--ddr-read", action="store_true", help="opt in to the fixed read-only FPGA DDR diagnostic (Nano fpgaload only)")
    parser.add_argument("--menu-present", action="store_true", help="present three Tenfoot frames through the sealed two-slot menu and independently close through firmware (Nano fpgaload only)")
    parser.add_argument("--computer-control", action="store_true", help="opt in to the owned control-only ZX81 command diagnostic (Nano fpgaload only)")
    parser.add_argument("--computer-reload", action="store_true", help="run two fixed-package load/Run/return cycles; requires --computer-control")
    parser.add_argument("--computer-storage-return", action="store_true", help="enable owned SD return and fresh retention between computer sessions")
    parser.add_argument("--selected-programs", action="store_true", help="enable repeated selected-program execution for native Tenfoot (requires computer control, rearming, storage return and --tenfoot-serial)")
    parser.add_argument("--firmware-rom", type=Path, help="separate exact firmware image for the sealed Nano held-ROM profile")
    parser.add_argument("--rom-host-go", type=Path, help="host Go compiler for the shared retained ROM linker; required with --firmware-rom")
    parser.add_argument("--zx81-tape", type=Path, help="optional ZX81 .P image for the shared-shell SD catalogue")
    parser.add_argument("--initial-tape", action="store_true", help="select the matched secure initial-tape service; requires native computer ROM, shared USB and selected Tenfoot")
    parser.add_argument("--retain-configuration", action="store_true", help="retain the first program source and metadata after completion; reject reuse until reboot")
    parser.add_argument("--tenfoot-serial", action="store_true", help="run the full native Tenfoot app with explicit state-only UART output; requires --selected-programs, no HDMI grant")
    parser.add_argument("--c64-disk-swap", action="store_true",
                        help="opt in to retaining a native C64 disk set from FES/DISKSET.JSON")
    parser.add_argument("--lifecycle-trace", action="store_true",
                        help="record native launch checkpoints and USB shortcut state changes (Nano fpgaload only)")
    parser.add_argument("--watchdog-timeout", type=int, default=0,
                        help="opt-in DesignWare APB watchdog timeout in seconds [1, 60] (Nano fpgaload --tenfoot-serial only; requires --watchdog-clock-hz)")
    parser.add_argument("--watchdog-clock-hz", type=int, default=0,
                        help="explicit Agilex 5 L4 watchdog clock frequency in Hz [1000000, 400000000] (requires --watchdog-timeout)")
    parser.add_argument("--c64-network-scope", action="store_true",
                        help="pair the MAC client with one source-verified C64 control endpoint")
    parser.add_argument("--paired-ethernet", action="store_true",
                        help="build the matched C64 PIO launcher MAC0 client; requires --network-dhcp")
    parser.add_argument("--hdmi-bus", type=int, default=None,
                        help="opt-in Agilex 5 DW_apb_i2c bus index [0, 4] for ADV7513 HDMI TX (Nano display with hdmi_i2c profile; dormant on shipped fpgaload SD profiles)")
    parser.add_argument("--hdmi-clock-hz", type=int, default=0,
                        help="optional Agilex 5 I2C input clock frequency in Hz [2000000, 400000000] (requires --hdmi-bus)")
    parser.add_argument("--hdmi-addr", default="",
                        help="optional ADV7513 7-bit I2C address 0x39 or 0x3d (requires --hdmi-bus; default 0x39)")
    parser.add_argument("--hdmi-audio", action="store_true",
                        help="opt in to 48 kHz LPCM HDMI audio packets when supported by EDID (requires --hdmi-bus)")
    parser.add_argument("--network-dhcp", action="store_true",
                        help="opt in to DHCPv4 + T1/T2 lease renewal on network-enabled Nano fpgaload --tenfoot-serial")
    parser.add_argument("--network-dhcp-hostname", default="",
                        help="optional DHCPv4 option 12 hostname (requires --network-dhcp)")
    parser.add_argument("--network-sntp-server", default="",
                        help="optional IPv4 SNTPv4 server to sync UTC clock on network-enabled Nano fpgaload --tenfoot-serial")
    parser.add_argument("--network-sntp-port", type=int, default=0,
                        help="optional UDP port for --network-sntp-server (default 123)")
    parser.add_argument("--network-allow-100m", action="store_true",
                        help="opt in to XGMAC 100BASE-TX full duplex alongside 1000BASE-T on network-enabled Nano fpgaload --tenfoot-serial")
    parser.add_argument("--network-recover-link-flap", action="store_true",
                        help="opt in to non-fatal PHY carrier flap recovery + link-up DHCP verification on network-enabled Nano fpgaload --tenfoot-serial")
    parser.add_argument("--agent-port", type=int, default=0,
                        help="opt-in TCP port [1, 65535] for FogCast targethttp API on network-enabled Nano fpgaload --tenfoot-serial (dormant on shipped SD profiles)")
    parser.add_argument("--agent-target-id", default="",
                        help="opt-in lowercase UUID target_id for Nano fpgaload agentapi (required with --agent-mdns)")
    parser.add_argument("--agent-allow-unauthenticated", action="store_true",
                        help="allow unauthenticated Nano agentapi requests instead of loading FES/AGENT.TOK from FAT32 (for closed tests only)")
    parser.add_argument("--agent-mdns", action="store_true",
                        help="opt in to _fogcast._tcp mDNS advertisement on network-enabled Nano fpgaload (requires --agent-target-id)")
    parser.add_argument("--agent-instance", default="",
                        help="optional mDNS service instance name (requires --agent-mdns)")
    parser.add_argument("--agent-host", default="",
                        help="optional mDNS .local hostname (requires --agent-mdns)")
    parser.add_argument("--agent-ota", action="store_true",
                        help="opt in to /v1/ota* A/B endpoints on network-enabled Nano fpgaload (requires --writable-storage-plan)")
    parser.add_argument("--agent-packages", action="store_true",
                        help="opt in to /v1/core-packages and /v1/core-selections endpoints on network-enabled Nano fpgaload (requires --writable-storage-plan)")
    parser.add_argument("--output", required=True, type=Path)
    parser.add_argument("--module-cache", type=Path,
                        default=ROOT / "out/embedded-base-tools/tamago/mod")
    parser.add_argument("--host", type=Path, default=ROOT / "out/embedded-base-tools/fogcast-host",
                        help="FogCast embedded host executable (tenfoot only)")
    parser.add_argument("--disk", type=Path,
                        help="persistent regular FAT32 image beneath out/; created if absent")
    parser.add_argument("--input", choices=("usb", "uart"), default="usb",
                        help="explicit keyboard backend (tenfoot only)")
    parser.add_argument("--dhcp", action="store_true",
                        help="acquire guest IPv4 via DHCPv4 instead of static addressing (QEMU network only)")
    parser.add_argument("--interactive", action="store_true",
                        help="keep tenfoot running; USB keys use the QEMU window, Ctrl-] in terminal exits")
    parser.add_argument("--display", default=None,
                        help="QEMU display backend: defaults to sdl interactively, none for checks")
    parser.add_argument("--timeout", type=float, default=90,
                        help="startup or per-action deadline, seconds (not interactive runtime)")
    args = parser.parse_args()
    try:
        require_experiment()
    except ValueError as error:
        parser.error(str(error))
    if args.program=="programfetch":
        if args.board!="qemu" or args.export_root is None or not args.program_id:
            parser.error('programfetch requires QEMU, --export-root and --program-id')
    elif args.export_root is not None or args.program_id is not None:
        parser.error('--export-root and --program-id require programfetch')
    if args.dhcp and (args.board != "qemu" or args.program != "network"):
        parser.error("--dhcp requires QEMU network")
    if args.board == "de25-nano":
        from build import build
        try:
            build(args)
        except (ValueError, OSError, subprocess.CalledProcessError) as error:
            parser.error(str(error))
        return
    if any((args.shared_core_shell, args.spectrum48_build, args.spectrum48_package, args.spectrum48_rom, args.spectrum48_tape,
            args.c64_build, args.c64_package, args.c64_rom, args.c64_d64, args.c64_disk_swap, args.zx81_tape, args.tenfoot_uart_only)):
        parser.error('native upload shell requires --board de25-nano')
    if args.arm64_features:
        parser.error('--arm64-features requires --board de25-nano')
    if args.sd_write_plan is not None or args.writable_storage_plan is not None or args.program in ('sdwrite','sdfile') or args.sd_scratch_inspect or args.sd_transfer_clock:
        parser.error('SD write diagnostics require --board de25-nano')
    if args.sd_bus_width != 1 or args.sd_multi_block or args.sd_cmd23 or args.sd_adma2:
        parser.error('SD transport options require --board de25-nano')
    if args.menu_project is not None or args.firmware_rom is not None or args.rom_host_go is not None or args.shared_usb_input is not None or args.usb_input is not None or args.profile is not None or args.package_id is not None or args.hps_first_project is not None or args.ddr_read or args.menu_present or args.computer_control or args.computer_reload or args.computer_storage_return or args.selected_programs or args.tenfoot_serial or args.retain_configuration or args.initial_tape or args.lifecycle_trace or args.watchdog_timeout or args.watchdog_clock_hz or args.hdmi_bus is not None or args.hdmi_clock_hz or args.hdmi_addr or args.hdmi_audio or args.c64_network_scope or args.paired_ethernet or args.network_dhcp or args.network_dhcp_hostname or args.network_sntp_server or args.network_sntp_port or args.network_allow_100m or args.network_recover_link_flap or args.agent_port or args.agent_target_id or args.agent_allow_unauthenticated or args.agent_mdns or args.agent_instance or args.agent_host or args.agent_ota or args.agent_packages:
        parser.error("--profile, --package-id and --hps-first-project require --board de25-nano")
    if args.program in ("fpga", "sdpackages", "hpsio", "usbcheck", "fpgaload"):
        parser.error("this diagnostic requires the Nano firmware service; QEMU does not emulate it")
    if args.qemu is None:
        parser.error("--board qemu requires --qemu")
    output = args.output.resolve()
    if output.exists():
        parser.error("output exists; choose a new directory to retain earlier evidence")
    if not output.is_relative_to(ROOT / "out"):
        parser.error("output must be beneath this worktree's out/ directory")
    if args.timeout <= 0 or args.timeout > 300:
        parser.error("timeout must be in (0, 300] seconds")
    if args.interactive and args.program != "tenfoot":
        parser.error("--interactive requires tenfoot")
    disk = (args.disk or output / "fat32.img").resolve()
    if args.program in ("packages", "admission", "play", "programfetch") and disk.exists():
        parser.error("package diagnostics require a fresh disk image")
    if not disk.is_relative_to(ROOT / "out") or (disk.exists() and not disk.is_file()):
        parser.error("disk must be a regular file beneath this worktree's out/")
    if args.program == "storage" and not disk.is_file():
        parser.error("storage requires --disk with an existing FAT32 regular-file image")
    if "," in str(output) or "," in str(disk):
        parser.error("output/disk paths cannot contain a comma (QEMU option separator)")
    output.mkdir(parents=True, mode=0o700)
    compiler, qemu = args.compiler.resolve(), args.qemu.resolve()
    env = dict(os.environ, GOOS="tamago", GOARCH="arm64", CGO_ENABLED="0",
               GOOSPKG="github.com/usbarmory/tamago", GOTOOLCHAIN="local",
               GOENV="off", GOWORK="off", GOPROXY="off", GOSUMDB="off",
               GOMODCACHE=str(args.module_cache.resolve()),
               GOCACHE=str(ROOT / "out/embedded-base-tools/tamago/cache"))
    record = {"status": "incomplete", "program": args.program,
              "classification": "QEMU-only native Go bare metal; not DE25 hardware",
              "commands": [], "environment": {k: env[k] for k in (
                  "GOOS", "GOARCH", "CGO_ENABLED", "GOOSPKG", "GOTOOLCHAIN",
                  "GOENV", "GOWORK", "GOPROXY", "GOSUMDB", "GOMODCACHE", "GOCACHE")},
              "input": args.input if args.program in ("tenfoot", "play") else None,
              "limitations": ["QEMU USB is not a DE25 DWC2 controller",
                              "virtio block is not a physical SD controller",
                              "synthetic catalog files are not playable ROMs",
                              "clean-reboot persistence is not power-loss atomicity"]}
    host_process, host_log, disk_lock = None, None, None
    export_server,export_thread=None,None
    if args.program in ("packages", "admission", "play"):
        record["limitations"] = ["package inspection is not hardware admission",
                                "synthetic shared corpus, not deployable RBFs",
                                "no FPGA programming or ROM linking",
                                "largest production-package latency is unqualified"]

    def save():
        (output / "result.json").write_text(json.dumps(record, indent=2) + "\n")

    def command_record(command):
        record["commands"].append([str(x) for x in command])
        save()

    def checked(name, command, *, native=False, utc=False):
        command_record(command)
        run_env = env if native else os.environ
        if utc:
            run_env = dict(run_env, TZ="UTC")
        result = subprocess.run([str(x) for x in command], cwd=APP,
                                env=run_env,
                                stdout=subprocess.PIPE, stderr=subprocess.STDOUT, timeout=180)
        (output / (name + ".log")).write_bytes(result.stdout)
        if result.returncode:
            raise RuntimeError(f"{name} exited {result.returncode}; inspect {output / (name + '.log')}")
        return result.stdout.decode(errors="replace")

    def preferences(name):
        path = output / (name + ".json")
        checked(name, ["mcopy", "-m", "-i", disk, "::FES/PREFS.JSON", path], utc=True)
        mtime = datetime.fromtimestamp(path.stat().st_mtime, tz=timezone.utc)
        return json.loads(path.read_bytes().rstrip(b" \r\n\t\0")), mtime

    def prepare_host():
        nonlocal host_process, host_log
        host = args.host.resolve()
        record["host_sha256"] = sha(host)
        directory = output / "host"
        library = directory / "library"
        library.mkdir(parents=True)
        # Real directory scanning and HTTP serving, with deliberately synthetic
        # files. Nothing attempts to execute or qualify these as game software.
        for number, name in enumerate(("Aster", "Borealis", "Comet"), 1):
            (library / (name + ".sfc")).write_bytes(
                (f"FES synthetic catalog sample {number}: {name}\n".encode() * 1024)[:32768])
        record["catalog_files_sha256"] = {p.name: sha(p) for p in sorted(library.iterdir())}
        config = directory / "config.toml"
        config.write_text('selected_target = "unavailable"\nrequest_timeout_seconds = 3\nupload_timeout_seconds = 5\n' +
                          f"state = {json.dumps(str(directory / 'state'))}\n" +
                          f"staging = {json.dumps(str(directory / 'staging'))}\n" +
                          '[[targets]]\nname = "unavailable"\nenabled = false\n' +
                          '[[libraries]]\nid = "native-snes"\nsystem = "snes"\n' +
                          f"root = {json.dumps(str(library))}\n")
        ready = directory / "ready.json"
        command = [host, "--config", config, "--ready-file", ready]
        command_record(command)
        host_log = (directory / "console.log").open("wb")
        host_process = subprocess.Popen([str(x) for x in command], stdout=host_log, stderr=host_log)
        deadline = time.monotonic() + args.timeout
        while not ready.exists():
            if host_process.poll() is not None or time.monotonic() >= deadline:
                raise RuntimeError(f"private FogCast host did not become ready; inspect {directory / 'console.log'}")
            time.sleep(0.05)
        base = json.loads(ready.read_text())["base"]
        address = urlparse(base)
        if address.scheme != "http" or address.hostname != "127.0.0.1" or not address.port:
            raise RuntimeError("private host returned an unexpected listen URL")
        with urlopen(base + "/api/v1/games", timeout=args.timeout) as response:
            catalog = json.load(response)
        (directory / "catalog.json").write_text(json.dumps(catalog, indent=2) + "\n")
        games = catalog.get("games", [])
        if len(games) != 3:
            raise RuntimeError(f"expected 3 scanned sample files, host returned {len(games)} games")
        record["host"] = {"base": base, "guest_base": f"http://10.0.2.2:{address.port}",
                          "catalog_count": len(games), "catalog_ids": sorted(g["id"] for g in games),
                          "config_sha256": sha(config)}
        return record["host"]["guest_base"]

    def lock_disk():
        nonlocal disk_lock
        disk.parent.mkdir(parents=True, exist_ok=True)
        disk_lock = Path(str(disk) + ".lock").open("a+")
        try:
            fcntl.flock(disk_lock, fcntl.LOCK_EX | fcntl.LOCK_NB)
        except BlockingIOError:
            disk_lock.close()
            disk_lock = None
            raise RuntimeError(f"disk is busy in another runner: {disk}") from None
        disk_lock.seek(0)
        disk_lock.truncate()
        disk_lock.write(f"pid={os.getpid()} disk={disk}\n")
        disk_lock.flush()

    def format_disk():
        fresh = not disk.exists()
        disk.parent.mkdir(parents=True, exist_ok=True)
        if fresh:
            with disk.open("xb") as stream:
                stream.truncate(128 << 20)
            if formatter := shutil.which("mkfs.fat"):
                checked("format", [formatter, "-F", "32", "-n", "FESNATIVE", disk])
            else:
                formatter = shutil.which("mformat")
                if not formatter:
                    raise RuntimeError("install dosfstools (mkfs.fat) or mtools (mformat) to create FAT32")
                checked("format", [formatter, "-i", disk, "-F", "-v", "FESNATIVE", "::"])
            record["fat_formatter"] = {"path": formatter, "sha256": sha(Path(formatter))}
            checked("mkdir-fat", ["mmd", "-i", disk, "::FES"])
        return fresh

    def prepare_disk(api_url, extra_boot=None):
        fresh = format_disk()
        if fresh:
            initial = output / "preferences-initial.json"
            data = json.dumps({"safe_area_pct": 0.05, "layout": "grid",
                               "attract_enabled": False, "home": "library"}).encode() + b"\n"
            initial.write_bytes(data.ljust(4096, b" "))
            # Stamp 1980-01-02T00:00:00Z so post-boot checks prove the guest
            # updated PREFS.JSON's FAT32 timestamp from the PL031 RTC wall clock.
            os.utime(initial, (315619200, 315619200))
            checked("write-prefs", ["mcopy", "-m", "-i", disk, initial, "::FES/PREFS.JSON"], utc=True)
        boot = output / "boot.json"
        boot_cfg = {"api_url": api_url, "api_host": urlparse(record["host"]["base"]).netloc, "input": args.input}
        if args.dhcp:
            boot_cfg["dhcp"] = True
        if extra_boot:
            boot_cfg.update(extra_boot)
        boot.write_text(json.dumps(boot_cfg) + "\n")
        checked("write-boot", ["mcopy", "-o", "-i", disk, boot, "::FES/BOOT.JSON"])
        record["disk"] = {"path": str(disk), "created": fresh, "bytes": disk.stat().st_size,
                          "before_sha256": sha(disk), "boot_config_sha256": sha(boot)}
        initial_prefs, initial_mtime = preferences("preferences-before")
        record["initial_preferences"] = initial_prefs
        record["preferences_timestamps"] = {"before_utc": initial_mtime.isoformat()}
        if fresh and initial_mtime.year != 1980:
            raise RuntimeError(f"expected seeded 1980 FAT32 timestamp before boot, got {initial_mtime.isoformat()}")
        return initial_mtime

    def ready(guest, expected):
        guest.wait(lambda text: "FES_TENFOOT_READY" in text, args.timeout, "tenfoot ready")
        text = guest.text
        for marker in ("FES_BOOT_CONFIG", "FES_STORAGE_READY", "FES_NETWORK_READY",
                       f"FES_PREFERENCES_LOADED layout={expected}"):
            if marker not in text:
                raise RuntimeError(f"missing startup evidence: {marker}")
        if args.input == "usb" and "FES_USB_READY" not in text:
            raise RuntimeError("no USB enumeration evidence")
        catalog_lines = re.findall(r"FES_CATALOG ids=(\[[^\r\n]*\])", text)
        if not catalog_lines or sorted(json.loads(catalog_lines[-1])) != record["host"]["catalog_ids"]:
            raise RuntimeError("guest catalog IDs differ from the real host scanner response")
        available = [f for f in frames(text) if f["titles"] >= 3 and f["layout"] == expected]
        if not available:
            raise RuntimeError("ready marker has no matching rendered catalog frame")
        return available[-1]

    package_sources = set()
    package_directory = None
    package_cases = []
    tenfoot_package_archives = []
    started = time.monotonic()
    try:
        record["compiler_sha256"] = sha(compiler)
        record["compiler_version"] = checked("compiler", [compiler, "version"], native=True).strip()
        if "go1.26.5 " not in record["compiler_version"]:
            raise RuntimeError("this experiment pins the TamaGo Go 1.26.5 compiler")
        record["qemu_sha256"] = sha(qemu)
        record["qemu_version"] = checked("qemu", [qemu, "--version"]).strip()
        if args.program == "tenfoot" and not args.interactive:
            tenfoot_package_archives, pkg_sources = _prepare_tenfoot_packages(ROOT)
            package_sources.update(pkg_sources)
        if args.program == "packages":
            from package_fixtures import prepare
            package_directory, package_cases, package_sources = prepare(ROOT, output)
            record["package_fixtures"] = {
                "cases": package_cases,
                "files_sha256": {p.name: sha(p) for p in sorted(package_directory.iterdir())}}
        if args.program in ("admission", "play"):
            from admission_fixtures import prepare
            record["oracle_compiler_sha256"] = sha(Path(shutil.which("c++")).resolve())
            record["oracle_compiler"] = checked("oracle-compiler", ["c++", "--version"])
            package_directory, package_cases, package_sources = prepare(ROOT, output, checked)
            record["admission_policy"] = json.loads((package_directory / "RUNTIME.JSON").read_text())
            record["admission_cases"] = package_cases
            record["linked_cases"] = json.loads((package_directory / "LINKS.JSON").read_text())
            record["oracle_sha256"] = sha(output / "admission-oracle")
            record["oracle_system_headers_sha256"] = sha(output / "oracle-system-headers.json")
            record["limitations"] = ["trusted runner-owned model policy; not authenticated admission",
                                     "C++ compatibility check is not full physical runtime admission",
                                     "DE10 fixture target, not DE25 support", "synthetic payloads, software completions",
                                     "ROM linking uses Cyclone V synthetic vectors; no FPGA programming, live GP identity or tenfoot Play"]
        target = "tenfoot" if args.program == "play" else args.program
        if args.program == "play":
            if args.input != "usb":
                raise RuntimeError("Play diagnostic requires USB input")
            record["host_go"] = checked("host-go", ["go", "version"])
            host_go = Path(checked("host-go-root", ["go", "env", "GOROOT"]).strip()) / "bin/go"
            record["host_go_sha256"] = sha(host_go)
            helper = output / "session-fixtures"
            checked("session-fixtures-build", ["env", "GOWORK=off", "GOTOOLCHAIN=local", "GOPROXY=off", "GOSUMDB=off", host_go, "build", "-mod=readonly", "-o", helper, "./cmd/session-fixtures"])
            checked("session-fixtures", [helper, package_directory, output / "admission-oracle"])
            record["session_fixtures_sha256"] = sha(helper)
            record["model_config"] = json.loads((package_directory / "PLAY.JSON").read_text())
            package_sources.update((APP / "cmd/session-fixtures").glob("*.go"))
            record["admission_policy"] = json.loads((package_directory / "RUNTIME.JSON").read_text())
        deps = checked("packages", [compiler, "list", "-deps", "-json", "-mod=readonly",
                                    "./cmd/" + target], native=True)
        files = {APP / name for name in ("go.mod", "go.sum", "run.py", "host_support.py", "package_fixtures.py", "admission_fixtures.py", "play_support.py", "toolchain.lock.toml")}
        files.update(package_sources)
        modules = {}
        for package in objects(deps):
            if module := package.get("Module"):
                modules[module["Path"]] = module
            directory = Path(package["Dir"])
            if directory.is_relative_to(ROOT):
                for field in ("GoFiles", "CgoFiles", "CFiles", "HFiles", "SFiles", "EmbedFiles"):
                    files.update(directory / f for f in package.get(field, []))
        record["modules"] = modules
        record["source_sha256"] = {str(p.relative_to(ROOT)): sha(p) for p in sorted(files)}
        elf = output / (args.program + ".elf")
        checked("build", [compiler, "build", "-mod=readonly", "-trimpath", "-ldflags",
                           "-T 0x40020000 -R 0x1000", "-o", elf, "./cmd/" + target], native=True)
        record["elf_sha256"], record["elf_bytes"] = sha(elf), elf.stat().st_size
        data = elf.read_bytes()
        if data[:6] != b"\x7fELF\x02\x01" or struct.unpack_from("<H", data, 18)[0] != 183:
            raise RuntimeError("expected a little-endian AArch64 ELF")
        phoff = struct.unpack_from("<Q", data, 32)[0]
        phsize, phcount = struct.unpack_from("<HH", data, 54)
        if any(struct.unpack_from("<I", data, phoff + n * phsize)[0] == 3 for n in range(phcount)):
            raise RuntimeError("bare-metal image unexpectedly has an ELF interpreter")
        record.update(elf_machine="AArch64", elf_interpreter=None)
        checked("image-go-version", [compiler, "version", "-m", elf], native=True)
        display = args.display or ("sdl" if args.interactive else "none")
        if args.program in ("probe", "mapcheck", "fabric", "storage"):
            if args.program == "storage":
                lock_disk()
                record["disk"] = {"path": str(disk), "before_sha256": sha(disk)}
            with Guest(qemu, elf, output / "boot-1", command_record, disk=disk if args.program == "storage" else None, display=display) as guest:
                marker = {"probe": "FES_NATIVE_GO_PROBE PASS", "mapcheck": "FES_NATIVE_CPU_MAP PASS", "fabric": "FES_FABRIC_MODEL PASS", "storage": "FES_STORAGE_PROBE PASS"}[args.program]
                guest.wait(lambda text: marker in text, args.timeout, "diagnostic completion")
                if args.program == "probe":
                    rtc_rows = re.findall(
                        r"^PASS rtc pl031 rev=(\d+) utc=(\d{4}-\d{2}-\d{2}T\d{2}:\d{2}:\d{2}Z)\r?$",
                        guest.text,
                        re.MULTILINE,
                    )
                    if len(rtc_rows) != 1:
                        raise RuntimeError("probe output is missing PL031 RTC observation")
                    rtc_rev, rtc_utc = int(rtc_rows[0][0]), rtc_rows[0][1]
                    if int(rtc_utc[:4]) < 2020:
                        raise RuntimeError(f"PL031 RTC reported implausible UTC timestamp: {rtc_utc}")
                    record["rtc_observation"] = {"controller": "pl031", "revision": rtc_rev, "utc": rtc_utc}
                if args.program == 'mapcheck':
                    pattern=(r'FES_NATIVE_CPU_MAP PASS el=1 sctlr=([0-9a-f]{1,16}) tcr=200003519 root=40004000 mair=44ff00 '
                             r'mmfr0=([0-9a-f]{1,16}) mpidr=([0-9a-f]{1,16}) reads=([0-9]{1,5}) translations=([0-9]{1,5}) '
                             r'bytes=402653188 descriptor_sha256=([0-9a-f]{64}) mapping_only=1\r?\n')
                    guest.wait(lambda text: re.search(pattern,text) is not None,args.timeout,'complete native CPU mapping observation')
                    rows=re.findall(pattern,guest.text)
                    if len(rows)!=1 or any(int(rows[0][i])<=0 for i in (3,4)) or int(rows[0][5],16)==0:
                        raise RuntimeError('native CPU mapping observation is incomplete or differs from the QEMU contract')
                    record['cpu_mapping_observation']={'sctlr':int(rows[0][0],16),'mmfr0':int(rows[0][1],16),
                        'mpidr':int(rows[0][2],16),'table_reads':int(rows[0][3]),'translations':int(rows[0][4]),
                        'descriptor_sha256':rows[0][5],'mapping_only':True,'physical_admission':False}
            if args.program == "storage":
                record["disk"]["after_sha256"] = sha(disk)
                if record["disk"]["before_sha256"] != record["disk"]["after_sha256"]:
                    raise RuntimeError("read-only storage probe changed its disk")
            record["termination"] = "runner stopped its QEMU process after probe marker"
        elif args.program == "display":
            captures = []
            with Guest(qemu, elf, output / "boot-1", command_record, display=display, video=True) as guest:
                guest.wait(lambda text: "FES_DISPLAY_PROBE_READY frame=1" in text, args.timeout, "first scanout frame")
                captures.append(guest.screenshot("bars"))
                guest.send(b"n")
                guest.wait(lambda text: "FES_DISPLAY_PROBE PASS frame=2" in text, args.timeout, "second scanout frame")
                captures.append(guest.screenshot("inverted"))
            colors = ((255, 0, 0), (0, 255, 0), (0, 0, 255), (255, 255, 255))
            for number, capture in enumerate(captures):
                raw = (output / capture["ppm_path"]).read_bytes().split(b"\n", 3)
                if len(raw) != 4 or raw[:3] != [b"P6", b"1280 720", b"255"]:
                    raise RuntimeError("display probe capture geometry differs")
                row = b"".join(bytes(255 - c if number else c for c in rgb) * 320 for rgb in colors)
                if raw[3] != row * 720:
                    raise RuntimeError("display probe pixel order/content differs")
            record["screenshots"] = captures
            record["display_checks"] = "two actual QEMU scanout frames match every expected RGB pixel"
            record["termination"] = "runner stopped QEMU after copies; no display drain or guest shutdown proof"
        elif args.program == "programfetch":
            record['limitations']=['QEMU VirtIO and Lneto HTTP, not physical Ethernet',
                                   'content verification only; no compiled-platform admission or FPGA activation',
                                   'read-only FAT input; no package installation or physical SD writes',
                                   'network cancellation supplies no DMA containment']
            export=args.export_root.resolve(strict=True)
            selections=json.loads((export/'FES/CORESEL.JSN').read_bytes())
            catalog=json.loads((export/'FES/UI.JSON').read_bytes())
            chosen=[entry for entry in catalog['entries'] if entry['id']==args.program_id]
            if len(chosen)!=1: raise ValueError('program ID must select exactly one export entry')
            choice=selections['programs'][chosen[0]['program']]
            names={'FES/CORESEL.JSN','FES/UI.JSON',choice['path'],choice['metadata_path']}
            names.update(source['path'] for source in choice.get('sources',[]))
            if choice.get('tape'): names.add(choice['tape']['path'])
            files={}
            for name in sorted(names):
                candidate=export/name
                if not isinstance(name,str) or Path(name).is_absolute() or any(part in ('','.','..') for part in name.split('/')) or candidate.is_symlink() or not candidate.resolve(strict=True).is_relative_to(export) or not candidate.is_file() or candidate.stat().st_size>64<<20:
                    raise ValueError('invalid bounded export file')
                files[name]=candidate.read_bytes()
            requests=[]
            class ExportHandler(http.server.BaseHTTPRequestHandler):
                def do_GET(self):
                    name=unquote(urlparse(self.path).path).removeprefix('/')
                    if name not in files:
                        self.send_error(404);return
                    requests.append(name);data=files[name]
                    self.send_response(200);self.send_header('Content-Length',str(len(data)));self.end_headers();self.wfile.write(data)
                def log_message(self,*unused):pass
            export_server=http.server.ThreadingHTTPServer(('127.0.0.1',0),ExportHandler)
            export_thread=threading.Thread(target=export_server.serve_forever,daemon=True);export_thread.start()
            guest_source='http://10.0.2.2:'+str(export_server.server_port)
            lock_disk();format_disk()
            boot=output/'boot.json';boot.write_text(json.dumps({'program_source':guest_source,'program_id':args.program_id})+'\n')
            checked('write-boot',['mcopy','-i',disk,boot,'::FES/BOOT.JSON'])
            before=sha(disk)
            record['export']={'root':str(export),'files_sha256':{name:hashlib.sha256(data).hexdigest() for name,data in files.items()},'guest_source':guest_source,'id':args.program_id}
            with Guest(qemu,elf,output/'boot-1',command_record,disk=disk,display=display) as guest:
                guest.wait(lambda text:len(re.findall(r'^FES_PROGRAM_DOWNLOAD PASS ([^\r\n]+)\r?\n',text,re.MULTILINE))==1,args.timeout,'native program download')
                observed=json.loads(re.findall(r'^FES_PROGRAM_DOWNLOAD PASS ([^\r\n]+)\r?\n',guest.text,re.MULTILINE)[0])
                expected={'id':args.program_id,'package_id':choice['package_id'],'build_id':json.loads(files[choice['metadata_path']])['build_id'],'metadata_sha256':choice['metadata_sha256'],'rom_receipt_sha256':choice.get('rom_receipt_sha256',''),'tape_sha256':choice.get('tape',{}).get('sha256','')}
                if any(observed[key]!=value for key,value in expected.items()):raise RuntimeError('download identity differs from selected export')
                guest.wait(lambda text:'FES_PROGRAM_DOWNLOAD_SCOPE content_only=1 platform_admission=0 storage_writes=0 hardware=0 ' in text,args.timeout,'download scope')
                record['download']=observed
            record['export']['requests']=requests
            if set(requests)!=names or len(requests)!=len(names):raise RuntimeError('export file request set differs')
            if any(hashlib.sha256((export/name).read_bytes()).hexdigest()!=record['export']['files_sha256'][name] for name in files):raise RuntimeError('source export changed')
            record['disk']={'path':str(disk),'before_sha256':before,'after_sha256':sha(disk)}
            if sha(disk)!=before:raise RuntimeError('network delivery changed its read-only disk')
            record['termination']='runner stopped QEMU after content-only HTTP download; no installation or FPGA activation'
        elif args.program == "network":
            lock_disk()
            with contextlib.ExitStack() as stack:
                extra_boot = None
                dns_srv = sntp_srv = None
                if args.dhcp:
                    dns_srv = stack.enter_context(LocalDNSServer({"fes-host.local": "10.0.2.2"}))
                    sntp_srv = stack.enter_context(LocalSNTPServer())
                    extra_boot = {
                        "dns_host": "fes-host.local",
                        "dns_server": "10.0.2.2",
                        "dns_port": dns_srv.port,
                        "sntp_server": "10.0.2.2",
                        "sntp_port": sntp_srv.port,
                    }
                prepare_disk(prepare_host(), extra_boot=extra_boot)
                before = sha(disk)
                record["dhcp"] = bool(args.dhcp)
                boot_started = time.time()
                with Guest(qemu, elf, output / "boot-1", command_record, disk=disk, display=display) as guest:
                    guest.wait(lambda text: network_catalog(text) is not None, args.timeout, "HTTP catalog probe")
                    boot_finished = time.time()
                    ids = network_catalog(guest.text)
                    if sorted(ids) != record["host"]["catalog_ids"]:
                        raise RuntimeError("network probe catalog differs from private host")
                    if args.dhcp:
                        dhcp_rows = re.findall(
                            r"^FES_NETWORK_DHCP address=(\S+) gateway=(\S+) server=(\S+) lease_s=(\d+) dns=(\S+)\r?$",
                            guest.text,
                            re.MULTILINE,
                        )
                        if len(dhcp_rows) != 1:
                            raise RuntimeError("DHCP network probe is missing FES_NETWORK_DHCP lease evidence")
                        addr, gw, srv, lease_s, dns = dhcp_rows[0]
                        if int(lease_s) <= 0:
                            raise RuntimeError(f"DHCP network probe reported non-positive lease duration: {lease_s}")
                        record["dhcp_lease"] = {
                            "address": addr,
                            "gateway": gw,
                            "server": srv,
                            "lease_seconds": int(lease_s),
                            "dns": [] if dns == "none" else dns.split(","),
                        }

                        renew_rows = re.findall(
                            r"^FES_NETWORK_DHCP_RENEW address=(\S+) gateway=(\S+) server=(\S+) lease_s=(\d+)\r?$",
                            guest.text,
                            re.MULTILINE,
                        )
                        if len(renew_rows) != 1:
                            raise RuntimeError("DHCP network probe is missing FES_NETWORK_DHCP_RENEW evidence")
                        r_addr, r_gw, r_srv, r_lease_s = renew_rows[0]
                        if r_addr != addr or r_gw != gw or int(r_lease_s) <= 0:
                            raise RuntimeError(f"DHCP renewal evidence inconsistent: {renew_rows[0]}")
                        record["dhcp_renew"] = {
                            "address": r_addr,
                            "gateway": r_gw,
                            "server": r_srv,
                            "lease_seconds": int(r_lease_s),
                        }

                        dns_rows = re.findall(
                            r"^FES_NETWORK_DNS host=(\S+) ip=(\S+)\r?$",
                            guest.text,
                            re.MULTILINE,
                        )
                        if len(dns_rows) != 1:
                            raise RuntimeError("DHCP network probe is missing FES_NETWORK_DNS evidence")
                        dns_host, dns_ip = dns_rows[0]
                        if dns_host != "fes-host.local" or dns_ip != "10.0.2.2":
                            raise RuntimeError(f"unexpected DNS resolution result: {dns_rows[0]}")
                        dns_queries = dns_srv.queries
                        if "fes-host.local" not in dns_queries:
                            raise RuntimeError(f"local DNS server did not observe query for fes-host.local: {dns_queries}")
                        record["dns"] = {
                            "host": dns_host,
                            "ip": dns_ip,
                            "host_queries": len(dns_queries),
                        }

                        sntp_rows = re.findall(
                            r"^FES_NETWORK_SNTP server=(\S+) stratum=(\d+) unix=(\d+) rtt_ms=(\d+)\r?$",
                            guest.text,
                            re.MULTILINE,
                        )
                        if len(sntp_rows) != 1:
                            raise RuntimeError("DHCP network probe is missing FES_NETWORK_SNTP evidence")
                        s_srv, s_stratum, s_unix, s_rtt_ms = sntp_rows[0]
                        s_stratum_i, s_unix_i, s_rtt_i = int(s_stratum), int(s_unix), int(s_rtt_ms)
                        if s_srv != "10.0.2.2" or s_stratum_i != 1:
                            raise RuntimeError(f"unexpected SNTP server/stratum: {sntp_rows[0]}")
                        if s_unix_i < int(boot_started) - 5 or s_unix_i > int(boot_finished) + 10:
                            raise RuntimeError(
                                f"SNTP unix time {s_unix_i} outside boot window [{int(boot_started) - 5}, {int(boot_finished) + 10}]"
                            )
                        sntp_reqs = sntp_srv.requests
                        if sntp_reqs < 1:
                            raise RuntimeError("local SNTP server observed zero guest requests")
                        record["sntp"] = {
                            "server": s_srv,
                            "stratum": s_stratum_i,
                            "unix": s_unix_i,
                            "rtt_ms": s_rtt_i,
                            "host_requests": sntp_reqs,
                        }
            record["disk"] = {"path": str(disk), "before_sha256": before, "after_sha256": sha(disk)}
            if before != sha(disk):
                raise RuntimeError("read-only network probe changed its disk")
            record["termination"] = "runner stopped QEMU after actual IPv4/TCP/HTTP catalog; not guest shutdown"
        elif args.program == "keyboard":
            with Guest(qemu, elf, output / "boot-1", command_record, usb=True, display=display) as guest:
                guest.wait(lambda text: "FES_KEYBOARD_READY" in text, args.timeout, "keyboard initialization")
                guest.press("a")
                guest.wait(lambda text: "FES_KEYBOARD_EVENT key=a" in text, args.timeout, "USB keyboard input")
            record["termination"] = "runner stopped QEMU after actual USB/HID input; not guest shutdown"
        elif args.program == "play":
            from play_support import exercise
            lock_disk()
            if not format_disk():
                raise RuntimeError("Play diagnostic refuses an existing disk")
            for path in sorted(package_directory.iterdir()):
                checked("copy-" + path.name, ["mcopy", "-i", disk, path, "::FES/" + path.name])
            initial = output / "preferences-initial.json"
            initial.write_bytes(json.dumps({"home": "library", "attract_enabled": False, "layout": "grid"}).encode().ljust(4096, b" "))
            checked("write-prefs", ["mcopy", "-i", disk, initial, "::FES/PREFS.JSON"])
            boot = output / "boot.json"
            boot.write_text(json.dumps({"model": True, "input": "usb"})+"\n")
            checked("write-boot", ["mcopy", "-i", disk, boot, "::FES/BOOT.JSON"])
            before = sha(disk)
            with Guest(qemu, elf, output / "boot-1", command_record, disk=disk, usb=True, display=display) as guest:
                # Case labels are diagnostic expectations, not product API.
                entries = record["model_config"]["entries"]
                record["play_results"], record["screenshots"] = exercise(guest, entries, args.timeout)
            record["disk"] = {"path": str(disk), "before_sha256": before, "after_sha256": sha(disk)}
            if record["disk"]["before_sha256"] != record["disk"]["after_sha256"]:
                raise RuntimeError("Play diagnostic changed the input FAT32 image")
            record["termination"] = "tenfoot quit and model closed before runner reaped QEMU"
            record["limitations"] = ["software model sessions, no emulated game or physical programming", "Cyclone V synthetic vectors; no DE25 acceptance", "in-process model catalog, not production host/target orchestration", "no power-loss durability or hardware DMA proof"]
        elif args.program in ("packages", "admission"):
            lock_disk()
            if not format_disk():
                raise RuntimeError("package diagnostics refuse an existing disk")
            for path in sorted(package_directory.iterdir()):
                checked("copy-" + path.name, ["mcopy", "-i", disk, path, "::FES/" + path.name])
            before = sha(disk)
            with Guest(qemu, elf, output / "boot-1", command_record, disk=disk, ui=False) as guest:
                if args.program == "admission":
                    guest.wait(lambda text: "FES_NATIVE_ADMISSION PASS" in text, args.timeout, "model runtime admission")
                    observed = [json.loads(line) for line in re.findall(r"FES_ADMISSION_CASE ([^\r\n]+)", guest.text)]
                    expected = [{"name": c["name"], "package_id": c["package_id"], "code": c["expected"],
                                 "owner_unchanged": c["expected"] != "none",
                                 "native_compatibility_code": c["runtime_code"]} for c in package_cases]
                    if observed != expected:
                        raise RuntimeError("guest admission decisions differ from fixture expectations")
                    record["admission_results"] = observed
                    marker = f"FES_NATIVE_CONTRACT_COMPATIBILITY PASS cases={len(package_cases)} linked={len(record['linked_cases'])} physical_activation=unavailable"
                    if marker not in guest.text:
                        raise RuntimeError("guest did not complete native contract compatibility checks")
                    record["native_compatibility_checked"] = True
                    linked = [json.loads(line) for line in re.findall(r"FES_ROM_LINK_CASE ([^\r\n]+)", guest.text)]
                    projection = [{k: c[k] for k in ("name", "package_id", "programmed_sha256", "programmed_size")} for c in linked]
                    expected_linked = [{k: c[k] for k in ("name", "package_id", "programmed_sha256", "programmed_size")} for c in record["linked_cases"]]
                    if projection != expected_linked or any(not re.fullmatch("[0-9a-f]{64}", c["receipt_sha256"]) for c in linked) or "FES_RETAINED_ROM_LINKS PASS" not in guest.text:
                        raise RuntimeError("guest retained linking differs from Mistral oracle")
                    record["linked_results"] = linked
                else:
                    guest.wait(lambda text: "FES_NATIVE_PACKAGES PASS" in text, args.timeout, "package inspection")
                    observed = [json.loads(line) for line in re.findall(r"FES_PACKAGE_CASE ([^\r\n]+)", guest.text)]
                    expected = [{"name": c["name"], "accepted": c["valid"], "package_id": c["package_id"] if c["valid"] else ""}
                                for c in package_cases]
                    projection = [{k: c[k] for k in ("name", "accepted", "package_id")} for c in observed]
                    if projection != expected or "FES_PACKAGE_SOURCE_MUTATION PASS" not in guest.text:
                        raise RuntimeError("guest package results differ from the shared corpus")
                    record["package_results"] = observed
            after = sha(disk)
            if before != after:
                raise RuntimeError("package diagnostic changed the final FAT32 disk")
            record["disk"] = {"path": str(disk), "before_sha256": before, "after_sha256": after}
            record["termination"] = "runner quit QEMU after package diagnostic; no FPGA programming"
        else:
            lock_disk()
            agent_target_id = "11111111-2222-4333-8444-555555555555"
            agent_token = secrets.token_urlsafe(32)
            agent_boot = {
                "agent_port": 8080,
                "agent_target_id": agent_target_id,
                "agent_token": agent_token,
                "agent_mdns": True,
                "agent_instance": "FES-QEMU",
                "agent_host": "fes-qemu.local",
                "agent_ota": True,
                "agent_packages": True,
            }
            initial_mtime = prepare_disk(prepare_host(), extra_boot=agent_boot)
            initial = record["initial_preferences"].get("layout", "grid")
            if initial not in LAYOUT_NEXT:
                raise RuntimeError("unsupported initial layout in existing disk")
            screenshots = record["screenshots"] = []
            boot_started = datetime.now(timezone.utc)
            agent_host_port = _free_tcp_port()
            def read_agent(path, port=agent_host_port):
                req = Request(f"http://127.0.0.1:{port}" + path,
                              headers={"Authorization": "Bearer " + agent_token})
                with urlopen(req, timeout=args.timeout) as response:
                    return json.load(response)

            initial_slot = "A"
            target_slot = "B"
            ota_sha = ""
            pkg_a_id = pkg_b_id = target_pkg_id = target_pkg_sha = ""
            with Guest(qemu, elf, output / "boot-1", command_record, disk=disk, display=display,
                       usb=args.input == "usb", hostfwd=f"tcp:127.0.0.1:{agent_host_port}-:8080") as guest:
                first = ready(guest, initial)
                screenshots.append(guest.screenshot("initial"))
                if args.interactive:
                    print(f"Agent HTTP forwarded at http://127.0.0.1:{agent_host_port}/v1/health", flush=True)
                    print(f"Screenshot: {output / screenshots[-1]['path']}", flush=True)
                    guest.interactive()
                    screenshots.append(guest.screenshot("final"))
                else:
                    if "FES_AGENT_READY " not in guest.text:
                        raise RuntimeError("missing tenfoot agent startup marker: FES_AGENT_READY")
                    if "FES_OTA_READY " not in guest.text:
                        raise RuntimeError("missing tenfoot OTA startup marker: FES_OTA_READY")
                    if "FES_PACKAGES_READY " not in guest.text:
                        raise RuntimeError("missing tenfoot package-store startup marker: FES_PACKAGES_READY")
                    agent_base = f"http://127.0.0.1:{agent_host_port}"
                    with urlopen(f"{agent_base}/v1/health", timeout=args.timeout) as resp:
                        public_health = json.load(resp)
                    if public_health.get("target_id") or public_health.get("boot_id"):
                        raise RuntimeError("public health exposed the target or boot identity")
                    try:
                        with urlopen(f"{agent_base}/v1/kit/lease", timeout=args.timeout):
                            raise RuntimeError("guest agent accepted an anonymous lease read")
                    except HTTPError as err:
                        if err.code != 401:
                            raise
                    agent_health = read_agent("/v1/health")
                    if (not agent_health.get("ready") or agent_health.get("target_id") != agent_target_id or
                            agent_health.get("api_version") != "v1" or not agent_health.get("boot_id")):
                        raise RuntimeError(f"unexpected guest agent /v1/health: {agent_health}")
                    lease_status = read_agent("/v1/kit/lease")
                    if lease_status.get("state") != "blocked" or not lease_status.get("reason"):
                        raise RuntimeError("network-only frontend must report local execution unavailable")
                    agent_status = read_agent("/v1/status")
                    if agent_status.get("state") != "idle":
                        raise RuntimeError(f"unexpected guest agent /v1/status: {agent_status}")
                    diag_deadline = time.monotonic() + min(5.0, args.timeout)
                    agent_diag = {}
                    while True:
                        agent_diag = read_agent("/v1/diagnostics")
                        if agent_diag.get("mdns", {}).get("announcements", 0) >= 1:
                            break
                        if time.monotonic() >= diag_deadline:
                            raise RuntimeError(f"guest agent did not emit mDNS announcement: {agent_diag}")
                        time.sleep(0.1)
                    ota_initial = read_agent("/v1/ota")
                    initial_slot = ota_initial.get("active_slot")
                    if ota_initial.get("phase") != "idle" or initial_slot not in ("A", "B"):
                        raise RuntimeError(f"unexpected guest /v1/ota initial state: {ota_initial}")
                    if agent_diag.get("ota", {}).get("active_slot") != initial_slot:
                        raise RuntimeError(f"guest /v1/diagnostics missing matching ota state: {agent_diag}")
                    if agent_diag.get("storage", {}).get("sectors", 0) <= 0 or agent_diag.get("storage", {}).get("read_ops", 0) < 1:
                        raise RuntimeError(f"guest /v1/diagnostics missing storage telemetry: {agent_diag}")
                    if agent_diag.get("clock", {}).get("synced") is not True or agent_diag.get("clock", {}).get("sync_count", 0) < 1:
                        raise RuntimeError(f"guest /v1/diagnostics missing synced clock telemetry: {agent_diag}")
                    if agent_diag.get("irq", {}).get("lines", 0) <= 0:
                        raise RuntimeError(f"guest /v1/diagnostics missing IRQ telemetry: {agent_diag}")
                    target_slot = "B" if initial_slot == "A" else "A"
                    ota_payload = b"FES-TAMAGO-OTA-V2" * 256
                    ota_sha = hashlib.sha256(ota_payload).hexdigest()
                    stage_req = Request(
                        f"{agent_base}/v1/ota/stage",
                        data=ota_payload,
                        method="POST",
                        headers={
                            "Authorization": "Bearer " + agent_token,
                            "Content-Type": "application/octet-stream",
                            "X-OTA-Version": "2.0.0-qemu",
                            "X-OTA-Target": "qemu",
                            "X-OTA-SHA256": ota_sha,
                        },
                    )
                    with urlopen(stage_req, timeout=args.timeout) as resp:
                        ota_staged = json.load(resp)
                    if (ota_staged.get("state", {}).get("phase") != "staged" or
                            ota_staged.get("state", {}).get("pending_slot") != target_slot):
                        raise RuntimeError(f"unexpected guest /v1/ota/stage response: {ota_staged}")
                    activate_req = Request(f"{agent_base}/v1/ota/activate", data=b"", method="POST",
                                           headers={"Authorization": "Bearer " + agent_token})
                    with urlopen(activate_req, timeout=args.timeout) as resp:
                        ota_activated = json.load(resp)
                    if (ota_activated.get("phase") != "pending" or
                            ota_activated.get("pending_slot") != target_slot or
                            ota_activated.get("tries_remaining") != 3):
                        raise RuntimeError(f"unexpected guest /v1/ota/activate response: {ota_activated}")
                    (_, pkg_a_id, pkg_a_bytes), (_, pkg_b_id, pkg_b_bytes) = tenfoot_package_archives
                    with urlopen(Request(
                        f"{agent_base}/v1/core-packages",
                        headers={"Authorization": "Bearer " + agent_token},
                    ), timeout=args.timeout) as resp:
                        pkgs_initial = json.load(resp)
                    existing_pkg_ids = {p["package_id"] for p in pkgs_initial.get("packages", [])}
                    current_pkg_sel = next(
                        (s["package_id"] for s in pkgs_initial.get("selections", []) if s.get("core_id") == "fes.pong"),
                        "",
                    )
                    pkg_a_req = Request(
                        f"{agent_base}/v1/core-packages",
                        data=pkg_a_bytes,
                        method="POST",
                        headers={"Authorization": "Bearer " + agent_token,
                                 "Content-Type": "application/octet-stream"},
                    )
                    with urlopen(pkg_a_req, timeout=args.timeout) as resp:
                        pkg_a_status = resp.status
                        pkg_a_install = json.load(resp)
                    expected_a_status = 200 if pkg_a_id in existing_pkg_ids else 201
                    if (pkg_a_status != expected_a_status or
                            pkg_a_install.get("created") is not (pkg_a_id not in existing_pkg_ids) or
                            pkg_a_install.get("package", {}).get("package_id") != pkg_a_id):
                        raise RuntimeError(f"unexpected guest POST /v1/core-packages (pkgA) result: status={pkg_a_status} body={pkg_a_install}")
                    with urlopen(pkg_a_req, timeout=args.timeout) as resp:
                        pkg_a_repeat = json.load(resp)
                        if resp.status != 200 or pkg_a_repeat.get("created") is not False:
                            raise RuntimeError(f"expected idempotent 200 created=false on repeat upload: {pkg_a_repeat}")
                    pkg_b_req = Request(
                        f"{agent_base}/v1/core-packages",
                        data=pkg_b_bytes,
                        method="POST",
                        headers={"Authorization": "Bearer " + agent_token,
                                 "Content-Type": "application/octet-stream"},
                    )
                    with urlopen(pkg_b_req, timeout=args.timeout) as resp:
                        pkg_b_install = json.load(resp)
                    if pkg_b_install.get("package", {}).get("package_id") != pkg_b_id:
                        raise RuntimeError(f"unexpected guest POST /v1/core-packages (pkgB) result: {pkg_b_install}")
                    target_pkg_id = pkg_b_id if current_pkg_sel == pkg_a_id else pkg_a_id
                    target_pkg_bytes = pkg_b_bytes if target_pkg_id == pkg_b_id else pkg_a_bytes
                    target_pkg_sha = hashlib.sha256(target_pkg_bytes).hexdigest()
                    stale_expected = "0" * 64 if current_pkg_sel != "0" * 64 else "f" * 64
                    stale_sel_req = Request(
                        f"{agent_base}/v1/core-selections/fes.pong",
                        data=json.dumps({"expected_package_id": stale_expected, "package_id": target_pkg_id}).encode(),
                        method="PUT",
                        headers={"Authorization": "Bearer " + agent_token,
                                 "Content-Type": "application/json"},
                    )
                    try:
                        with urlopen(stale_sel_req, timeout=args.timeout):
                            raise RuntimeError("expected HTTP 409 conflict on stale core selection update")
                    except HTTPError as err:
                        err_body = json.loads(err.read().decode())
                        if err.code != 409 or err_body.get("error", {}).get("code") != "CORE_SELECTION_CONFLICT":
                            raise RuntimeError(f"unexpected stale core selection error: status={err.code} body={err_body}") from None
                    cas_sel_req = Request(
                        f"{agent_base}/v1/core-selections/fes.pong",
                        data=json.dumps({"expected_package_id": current_pkg_sel, "package_id": target_pkg_id}).encode(),
                        method="PUT",
                        headers={"Authorization": "Bearer " + agent_token,
                                 "Content-Type": "application/json"},
                    )
                    with urlopen(cas_sel_req, timeout=args.timeout) as resp:
                        sel_updated = json.load(resp)
                    if sel_updated != {"core_id": "fes.pong", "package_id": target_pkg_id}:
                        raise RuntimeError(f"unexpected PUT /v1/core-selections response: {sel_updated}")
                    pkg_diag = read_agent("/v1/diagnostics")
                    pkg_stats = pkg_diag.get("packages") or {}
                    if (pkg_stats.get("packages", 0) < 2 or
                            pkg_stats.get("selections", 0) < 1 or
                            pkg_stats.get("stored_bytes", 0) < len(pkg_a_bytes) + len(pkg_b_bytes)):
                        raise RuntimeError(f"unexpected package-store telemetry in /v1/diagnostics: {pkg_diag}")
                    record["agent_http"] = {
                        "health": agent_health,
                        "lease": lease_status,
                        "status": agent_status,
                        "diagnostics": agent_diag,
                    }
                    record["agent_packages_boot1"] = {
                        "package_a_id": pkg_a_id,
                        "package_b_id": pkg_b_id,
                        "selected_package_id": target_pkg_id,
                        "diagnostics_packages": pkg_stats,
                    }
                    record["agent_ota_boot1"] = {
                        "initial": ota_initial,
                        "staged": ota_staged,
                        "activated": ota_activated,
                    }
                    guest.press("right")
                    record["input_events"] = [{"source": args.input, "key": "right"}]
                    guest.wait(lambda text: any(f["seq"] > first["seq"] and f["focus"] != first["focus"]
                                                for f in frames(text)), args.timeout, "keyboard right navigation")
                    screenshots.append(guest.screenshot("right"))
                    count = guest.text.count("FES_PREFERENCES_SAVED")
                    expected = LAYOUT_NEXT[initial]
                    guest.press("l")
                    record["input_events"].append({"source": args.input, "key": "l"})
                    guest.wait(lambda text: any(f["layout"] == expected for f in frames(text)) and
                               text.count("FES_PREFERENCES_SAVED") > count,
                               args.timeout, "changed layout and saved preferences")
                    screenshots.append(guest.screenshot("layout"))
                record["first_boot_frames"] = frames(guest.text)
            if not args.interactive:
                pcap_bytes = (output / "boot-1" / "network.pcap").read_bytes()
                if b"_fogcast" not in pcap_bytes or agent_target_id.encode() not in pcap_bytes:
                    raise RuntimeError("tenfoot network.pcap missing _fogcast mDNS announcement for target_id")
                record["agent_mdns"] = {
                    "service": "_fogcast._tcp",
                    "target_id": agent_target_id,
                    "pcap_verified": True,
                }
            boot_finished = datetime.now(timezone.utc)
            saved, saved_mtime = preferences("preferences-after-first-boot")
            record["saved_preferences"] = saved
            record["preferences_timestamps"]["after_first_boot_utc"] = saved_mtime.isoformat()
            record["disk"]["after_first_boot_sha256"] = sha(disk)
            if not args.interactive:
                if saved.get("layout") != expected:
                    raise RuntimeError("FAT32 preference file does not contain selected layout")
                # FAT32 timestamps have 2-second granularity; require the guest write
                # to land within the live boot window (and advance past the 1980 seed
                # on fresh disks) so reused post-2020 disks cannot mask a stale mtime.
                min_expected = boot_started - timedelta(seconds=4)
                max_expected = boot_finished + timedelta(seconds=10)
                if saved_mtime.year < 2020 or saved_mtime < min_expected or saved_mtime > max_expected:
                    raise RuntimeError(
                        f"FAT32 preference timestamp {saved_mtime.isoformat()} is outside live boot window "
                        f"[{min_expected.isoformat()}, {max_expected.isoformat()}]"
                    )
                if record["disk"]["created"] and saved_mtime <= initial_mtime:
                    raise RuntimeError(f"FAT32 preference timestamp did not advance past {initial_mtime.isoformat()}")
                if len({s["sha256"] for s in screenshots}) != 3:
                    raise RuntimeError("QMP screenshots did not change with navigation and layout")
                extracted_ota = output / "extracted-ota-image.bin"
                checked("read-ota-image", ["mcopy", "-o", "-i", disk, f"::FES/OTA/SLOT{target_slot}/IMAGE.BIN", extracted_ota])
                if sha(extracted_ota) != ota_sha:
                    raise RuntimeError(f"staged slot {target_slot} IMAGE.BIN digest mismatch after boot-1")
                extracted_pkg = output / "extracted-core-package.fcore"
                checked("read-core-package", ["mcopy", "-o", "-i", disk, f"::FES/COREPKGS/{target_pkg_id}.fcore", extracted_pkg])
                if sha(extracted_pkg) != target_pkg_sha:
                    raise RuntimeError(f"persisted core package {target_pkg_id}.fcore digest mismatch after boot-1")
                boot2_port = _free_tcp_port()
                with Guest(qemu, elf, output / "boot-2", command_record, disk=disk, display=display,
                           usb=args.input == "usb", hostfwd=f"tcp:127.0.0.1:{boot2_port}-:8080") as guest:
                    ready(guest, expected)
                    if "FES_PACKAGES_READY " not in guest.text:
                        raise RuntimeError("boot-2 missing FES_PACKAGES_READY startup marker")
                    with urlopen(Request(
                        f"http://127.0.0.1:{boot2_port}/v1/core-packages",
                        headers={"Authorization": "Bearer " + agent_token},
                    ), timeout=args.timeout) as resp:
                        boot2_pkgs = json.load(resp)
                    boot2_pkg_ids = {p["package_id"] for p in boot2_pkgs.get("packages", [])}
                    if not {pkg_a_id, pkg_b_id}.issubset(boot2_pkg_ids):
                        raise RuntimeError(f"boot-2 did not retain uploaded core packages: {boot2_pkgs}")
                    with urlopen(Request(
                        f"http://127.0.0.1:{boot2_port}/v1/core-selections",
                        headers={"Authorization": "Bearer " + agent_token},
                    ), timeout=args.timeout) as resp:
                        boot2_sels = json.load(resp)
                    if {"core_id": "fes.pong", "package_id": target_pkg_id} not in boot2_sels:
                        raise RuntimeError(f"boot-2 did not retain selected core package {target_pkg_id}: {boot2_sels}")
                    record["agent_packages_boot2"] = {
                        "archive_sha256": target_pkg_sha,
                        "packages_count": len(boot2_pkg_ids),
                        "selections": boot2_sels,
                    }
                    if f"FES_OTA_READY active_slot={initial_slot} phase=pending " not in guest.text:
                        raise RuntimeError(f"boot-2 did not retain pending OTA state on {initial_slot}")
                    reboot_health = read_agent("/v1/health", boot2_port)
                    if (reboot_health.get("target_id") != agent_target_id or not reboot_health.get("boot_id") or
                            reboot_health["boot_id"] == agent_health["boot_id"]):
                        raise RuntimeError("guest agent identity did not distinguish the fresh boot of this target")
                    record["agent_http"]["reboot_health"] = reboot_health
                    ota_pending = read_agent("/v1/ota", boot2_port)
                    slot_key = "slot_b" if target_slot == "B" else "slot_a"
                    slot_rec = ota_pending.get(slot_key) or {}
                    if (ota_pending.get("active_slot") != initial_slot or
                            ota_pending.get("pending_slot") != target_slot or
                            ota_pending.get("phase") != "pending" or
                            ota_pending.get("tries_remaining") != 3 or
                            slot_rec.get("healthy") is not False or
                            slot_rec.get("version") != "2.0.0-qemu"):
                        raise RuntimeError(f"unexpected guest /v1/ota pending state across reboot: {ota_pending}")
                    cancel_req = Request(f"http://127.0.0.1:{boot2_port}/v1/ota/cancel", data=b"", method="POST",
                                           headers={"Authorization": "Bearer " + agent_token})
                    with urlopen(cancel_req, timeout=args.timeout) as resp:
                        ota_canceled = json.load(resp)
                    if ota_canceled.get("phase") != "idle" or ota_canceled.get("active_slot") != initial_slot:
                        raise RuntimeError(f"unexpected guest /v1/ota/cancel state: {ota_canceled}")
                    record["agent_ota_boot2"] = {
                        "image_sha256": ota_sha,
                        "pending": ota_pending,
                        "canceled": ota_canceled,
                    }
                    screenshots.append(guest.screenshot("restored"))
                    record["second_boot_frames"] = frames(guest.text)
                reboot_prefs, reboot_mtime = preferences("preferences-after-reboot")
                record["reboot_preferences"] = reboot_prefs
                record["preferences_timestamps"]["after_reboot_utc"] = reboot_mtime.isoformat()
                if record["reboot_preferences"].get("layout") != expected:
                    raise RuntimeError("saved layout was not retained across reboot")
                record["persistence"] = "verified FAT32 write, PL031 wall-clock timestamp, fresh QEMU boot, loaded preference and displayed layout"
            record["disk"]["final_sha256"] = sha(disk)
            record["termination"] = "runner quit its QEMU process(es) through QMP; not guest shutdown evidence"
        if any(sha(ROOT / path) != digest for path, digest in record["source_sha256"].items()):
            raise RuntimeError("source changed during build/run; repeat when edits finish")
        record["status"] = "interactive-completed" if args.interactive else "passed"
        print(f"FES_NATIVE_{args.program.upper()} {record['status'].upper()}")
        print(output / "result.json")
    except (OSError, RuntimeError, ValueError, subprocess.SubprocessError, KeyboardInterrupt) as exc:
        record.update(status="failed", error=str(exc) or type(exc).__name__)
        print(record["error"], file=sys.stderr)
        return 1
    finally:
        if export_server is not None:
            export_server.shutdown();export_server.server_close()
        if export_thread is not None: export_thread.join(timeout=3)
        stop(host_process)
        if host_log is not None:
            host_log.close()
        if disk_lock is not None:
            disk_lock.close()
        record["elapsed_seconds"] = time.monotonic() - started
        save()
    return 0


if __name__ == "__main__":
    sys.exit(main())
