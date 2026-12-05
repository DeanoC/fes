#!/usr/bin/env python3
"""Disk-bearing pc386 acceptance inside the managed Kit D25 claim."""

import argparse
import hashlib
import json
from pathlib import Path
import re
import secrets
import shutil
import subprocess
import tarfile
import time
import tomllib

from de25_conformance import Host, TEXT_KEYS, audio_windows, frame_delta, grab, judge_audio, rgb, tesseract
from pcxt_game_audio_capture import AudioRecorder

CAPTURE = {"id": "fes.capture.pc386-native", "major": 1, "minor": 0, "required": False}
READERS = r"""
for proc in /proc/[0-9]*; do
    exe=$(readlink "$proc/exe") || continue
    case "$exe" in
      */pc386-native-capture-reader)
        echo "reader ${proc##*/} $(awk '{print $22}' "$proc/stat")"
        grep 'fes-de25-window' "$proc/maps" || :
        for fd in "$proc"/fd/*; do readlink "$fd" || :; done | grep 'fes-de25-window' | sed 's/^/fd /' || :
        ;;
    esac
done
"""
DISKS = {
    "pmode": ("b4be6e29297168abb31ca536829cbd8a42e9fb05093d16793932ea51d72814b3", 260),
    "bench": ("e69a4cb6462a79c47f55adef11d41c652481017dd541ae980cf27beed5e4823c", 80),
}
QUAKE_COMMAND = "quake -condebug -nosound -nocdaudio +exec mode0.cfg +timedemo demo1"
DOS_KEYS = {**TEXT_KEYS, ">": "shift+period", "+": "shift+equal", "_": "shift+minus", "\\": "backslash"}
SCORE = re.compile(r"\b969\s+frames\s+(\d+\.\d)\s+seconds\s+(\d+\.\d)\s+fps\b", re.I)


def require(condition, message):
    if not condition:
        raise RuntimeError(message)


def package_contract(package, head, slug):
    with tarfile.open(package) as archive:
        descriptor = tomllib.loads(archive.extractfile("manifest.toml").read().decode())
    require(descriptor["build"]["revision"] == head, "pc386 package revision differs from the selected head")
    require(descriptor["core"]["id"] == "fes.pc386" and descriptor["target"]["platform"] == "de25_nano",
            "expected a DE25 pc386 package")
    models = set(re.findall(r"\bi?(486sx|486dx)\b", descriptor["core"]["description"].lower()))
    require(len(models) == 1, "pc386 manifest must identify one supported CPU model")
    model = models.pop()
    require(slug in {"fes.pc386", f"fes.pc386-{model}"}, f"pc386 slug {slug} disagrees with manifest model {model}")
    markers = [entry for entry in descriptor.get("interfaces", []) if entry["id"] == CAPTURE["id"]]
    require(not markers or (model == "486sx" and markers == [CAPTURE]),
            "native capture marker requires the fixed DE25 486SX contract")
    return model, bool(markers)


def capture_views(output):
    """Require the only capture process to have precisely the two read-only views."""
    readers, ranges = [], []
    for line in output.splitlines():
        bits = line.split()
        if not bits:
            continue
        if bits[0] == "reader":
            require(len(bits) == 3 and all(value.isdecimal() for value in bits[1:]), "invalid reader identity")
            readers.append(tuple(map(int, bits[1:])))
        elif bits[0] == "fd":
            raise RuntimeError("reader retained the full window descriptor")
        else:
            start, end = (int(value, 16) for value in bits[0].split("-"))
            ranges.append((int(bits[2], 16), end - start, bits[1]))
    require(len(readers) == 1 and sorted(ranges) == [
        (0x00a00000, 0x600000, "r--s"), (0x01005000, 0x11000, "r--s")
    ], f"unexpected DE25 capture process and mappings: {output}")
    return {"pid": readers[0][0], "start_ticks": readers[0][1], "ranges": sorted(ranges)}


def preflight(drives, model):
    disks = ("pmode", "bench") if model == "486dx" else ("pmode",)
    for name in disks:
        digest, cylinders = DISKS[name]
        path = drives / f"{name}.img"
        with path.open("rb") as stream:
            require(path.stat().st_size == cylinders * 16 * 63 * 512 and
                    hashlib.file_digest(stream, "sha256").hexdigest() == digest,
                    f"fixture identity mismatch: {path}")
    for tool in ("ffmpeg", "tesseract"):
        require(shutil.which(tool), f"required capture tool missing: {tool}")


def timedemo_visible(text):
    # The console FPS digits can be obscured by the Quake background. The
    # completion probe only advances to the separate score and mode checks.
    return re.search(r"(?im)\b969\s+frames\s+\d+[.,]\s*\d+\s+seconds\b", text) is not None


def timedemo_result(text):
    match = SCORE.search(text)
    if not match:
        return None
    # The log also prints a mode during startup. Require the response to
    # the explicit query issued after the timedemo.
    mode = re.search(r"(?im)vid_describecurrentmode[ \t\r]*\n[ \t]*320[ \t]*x[ \t]*200[ \t\r]*$",
                     text[match.end():])
    seconds, fps = map(float, match.groups())
    if mode and seconds > 0 and fps > 0 and abs(969 / seconds - fps) <= 0.06:
        return {"frames": 969, "seconds": seconds, "fps": fps, "mode": "320x200"}
    return None


def read_region(frame, video_filter, psm):
    cropped = frame.with_suffix(".ocr.png")
    subprocess.run(["ffmpeg", "-v", "error", "-y", "-i", str(frame), "-vf",
                    video_filter, "-frames:v", "1", str(cropped)], check=True, timeout=15)
    return tesseract(cropped, psm)


class Smoke:
    def __init__(self, args, receipt):
        self.args, self.receipt = args, receipt
        self.host = Host(args.api, args.fogcast, args.out)
        self.package = args.package.stem
        self.session = ""
        self.launched = False
        self.run_id = secrets.token_hex(6)
        self.generation = 0

    def record(self, check, evidence):
        self.receipt["checks"][check] = evidence
        print(check, evidence, flush=True)

    def cli(self, *args):
        rc, value, output = self.host.cli(*args)
        require(rc == 0, f"{args[0]} failed: {output[:400]}")
        return value

    def entry(self, name):
        digest, cylinders = DISKS[name]
        disk = self.cli("core-hard-disk-install", str((self.args.drives / f"{name}.img").resolve(strict=True)))
        require(disk.get("media_id") == digest, f"imported {name} differs from its pinned SHA-256")
        entry = self.cli("core-entry", f"D25 pc386 HIL {name} {self.run_id}", self.package, "hard-disk", digest)
        game = entry["game_id"]
        geometry = f"{cylinders}/16/63"
        self.cli("core-disk-geometry", game, self.package, digest, geometry)
        self.record(f"{name}_disk", {"game_id": game, "sha256": digest, "geometry": geometry})
        return game

    def keys(self, *tokens):
        for token in tokens:
            reply = self.host.tap(self.session, token)
            require(reply.get("ok") is True, f"HID {token} was not acknowledged: {reply}")
            time.sleep(0.15)

    def command(self, command):
        self.keys(*(DOS_KEYS.get(char, char) for char in command), "enter")
        time.sleep(0.5)

    def dos_command(self, command):
        # Clear pending FreeCOM input after boot. Quake's console must use
        # command() directly: Escape closes the console there.
        self.keys("escape")
        self.command(command)

    def frame(self, name):
        path = self.args.out / f"{name}.png"
        require(grab(self.args.video, path), f"HDMI capture failed: {name}")
        return path

    def wait_for(self, name, read, seconds):
        deadline = time.monotonic() + seconds
        for attempt in range(1, 100):
            frame = self.frame(f"{name}-{attempt:02d}")
            result = read(frame)
            if result:
                return {**result, "frame": frame.name}
            if time.monotonic() >= deadline:
                break
            time.sleep(3)
        raise RuntimeError(f"HDMI evidence timed out: {name}")

    def boot(self, game, name):
        self.launched = True
        response = self.host.req("/api/v1/session/launch", {"game_id": game, "target": "de25"}, timeout=180)
        require(response.get("state") == "active", f"launch failed: {response}")
        live = self.host.req("/api/v1/session")
        core = live.get("core_package") or {}
        generation = core.get("generation", 0)
        require(live.get("state") == "active" and live.get("game_id") == game and
                live.get("target_id") == self.args.target_id and core.get("package_id") == self.package
                and type(generation) is int and generation > self.generation,
                f"expected a new generation of the requested pc386 entry: {live}")
        self.generation = generation
        self.session = self.host.input_session()
        require(self.session, "pc386 HID session unavailable")

        menu_frames = 0

        def dos(frame):
            nonlocal menu_frames
            text = tesseract(frame, 11)
            if re.search(r"(?:error (?:reading|writing) to drive|sector not found)", text, re.I) and re.search(
                    r"(?:abort|ignore|retry)", text, re.I):
                raise RuntimeError(f"FreeDOS displayed a disk I/O error in {frame.name}")
            if (not name.startswith("quake") and
                    re.search(r"Select from Menu", text, re.I) and
                    re.search(r"Games:\s*DOS in conventional memory", text, re.I)):
                menu_frames += 1
                if menu_frames == 2:
                    self.keys("1")
                    self.record(name + "_selected_game_profile", {"frame": frame.name, "key": "1"})
            else:
                menu_frames = 0
            return {"session": live["id"], "generation": generation} if re.search(
                r"free\s*com", text, re.I
            ) and re.search(
                r"(?im)^\s*c[1i:][\\/n].{0,3}[>_d]", text
            ) else None

        self.record(name, self.wait_for(name, dos, 90))

    def stop(self, name):
        reply = self.host.req("/api/v1/session/stop", {"target": "de25"}, timeout=90)
        live = self.host.req("/api/v1/session")
        require(not reply.get("error") and live.get("state") == "idle", f"pc386 failed to stop: {reply}, {live}")
        self.launched = False
        self.record(name, {"state": live["state"]})

    def readers(self, name):
        reply = subprocess.run([self.args.kssh, "D25", READERS], text=True,
                               stdout=subprocess.PIPE, stderr=subprocess.PIPE, check=True, timeout=15)
        (self.args.out / f"{name}-readers.txt").write_text(reply.stdout)
        return reply.stdout

    def start_capture(self, name):
        value = self.cli("recording", "start")
        capture = value.get("capture_id", "")
        require(value.get("state") == "recording" and re.fullmatch(r"[a-f0-9]{64}", capture),
                f"FogCast did not start native capture: {value}")
        # Allow the exec child to map, seal, close its descriptor and connect.
        time.sleep(2)
        reader = capture_views(self.readers(name))
        self.record(name, {"capture_id": capture, "generation": self.generation, **reader})
        return capture

    def stop_capture(self, name, capture):
        stopped = self.cli("recording", "stop", capture)
        require(stopped.get("capture_id") == capture, "recording Stop selected another capture")
        deadline = time.monotonic() + 120
        while True:
            result = self.cli("recording", "status", capture)
            require(result.get("capture_id") == capture and result.get("state") in
                    {"recording", "stopping", "encoding", "complete"}, f"unexpected recording state: {result}")
            if result["state"] == "complete":
                break
            require(time.monotonic() < deadline, "native recording did not publish")
            time.sleep(1)
        filename = f"pc386-{capture}.mkv"
        require(result.get("filename") == filename, f"invalid published clip: {result}")
        require(not self.readers(name + "-stopped").strip(), "reader still holds mappings after recording Stop")
        path = self.args.recordings / filename
        with path.open("rb") as stream:
            digest = hashlib.file_digest(stream, "sha256").hexdigest()
        probe = json.loads(subprocess.check_output(
            ["ffprobe", "-v", "error", "-count_frames", "-show_streams", "-of", "json", str(path)], timeout=25))
        video, audio = probe["streams"]
        require(video.get("codec_name") == "ffv1" and (video.get("width"), video.get("height")) == (320, 400)
                and int(video.get("nb_read_frames", 0)) > 100, f"invalid captured video: {video}")
        require(audio.get("codec_name") == "pcm_s16le" and audio.get("sample_rate") == "48000"
                and audio.get("channels") == 1, f"invalid captured audio: {audio}")
        wave = self.args.out / f"{name}-native.wav"
        # The HDMI levels helper takes stereo. Duplicate the already verified
        # mono track without applying FFmpeg's automatic channel gain.
        subprocess.run(["ffmpeg", "-v", "error", "-y", "-i", str(path), "-map", "0:a:0",
                        "-af", "pan=stereo|c0=c0|c1=c0", str(wave)], check=True, timeout=20)
        audio_ok, note = judge_audio(audio_windows(wave), {"min_rms": 250})
        require(audio_ok, f"native PCM was silent: {note}")
        self.record(name + "_published", {"filename": filename, "sha256": digest, "audio": note,
                    "frames": int(video["nb_read_frames"]), "width": 320, "height": 400, "sample_rate": 48000,
                    "strict_fogcast_completion": True})

    def doom(self, name, native=False):
        self.dos_command("cd doom")
        self.dos_command("doom")
        time.sleep(20)
        self.frame(f"{name}-title")
        for _ in range(4):
            self.keys("enter")
            time.sleep(1)
        time.sleep(5)
        before = self.frame(f"{name}-e1m1-before")
        hud = read_region(before, "crop=iw*0.11:ih*0.041:iw*0.245:ih*0.945,format=gray,scale=750:-1:flags=neighbor", 7)
        (self.args.out / f"{name}-e1m1-ocr.txt").write_text(hud)
        require(re.search(r"\bhealth\b", hud, re.I), "Doom gameplay HUD not detected")

        # Start capture after gameplay is visible. Fire in the level so
        # title music and menu sound effects cannot satisfy this check.
        capture = self.start_capture(name + "_native") if native else None
        audio_out = self.args.out if name == "doom" else self.args.out / f"{name}-audio"
        audio_out.mkdir(exist_ok=True)
        recorder = AudioRecorder(audio_out, "D25")
        recorder.start()
        try:
            self.keys("up", "up", "up", "left", "left", "leftctrl", "leftctrl")
            after = self.frame(f"{name}-e1m1-after")
        finally:
            recorder.stop()
        delta = frame_delta(rgb(before), rgb(after))
        require(delta is not None and delta >= 0.008, f"Doom movement not visible: {delta}")
        audio_ok, audio_note = judge_audio(audio_windows(recorder.path), {"min_rms": 450})
        require(audio_ok, f"Doom HDMI audio not detected: {audio_note}")
        self.record(name + "_e1m1", {"before": before.name, "after": after.name,
                    "frame_delta": delta, "audio": audio_note, "native_capture_running": native})
        if native:
            self.stop_capture(name + "_native", capture)
            self.keys("right", "right", "up")
            running = self.host.req("/api/v1/session")
            require(running.get("state") == "active" and
                    (running.get("core_package") or {}).get("generation") == self.generation,
                    "recording Stop changed the running core")
            responsive = self.frame(f"{name}-e1m1-after-recording-stop")
            motion = frame_delta(rgb(after), rgb(responsive))
            require(motion is not None and motion >= 0.008, "HDMI stopped responding after recording Stop")
            self.record(name + "_hdmi_after_recording_stop", {"frame": responsive.name, "frame_delta": motion})

    def quake(self):
        game = self.entry("bench")
        self.boot(game, "quake_freedos")
        self.dos_command("cd marks")
        self.dos_command("cd quakes")
        self.dos_command(QUAKE_COMMAND)
        time.sleep(95)

        def complete(frame):
            screen = tesseract(frame, 6)
            return {"timedemo_complete": True} if timedemo_visible(screen) else None

        self.record("quake_console", self.wait_for("quake-console", complete, 210))
        self.command("vid_describecurrentmode")
        self.command("quit")
        # DOS Quake shows a confirmation menu when a demo has been playing.
        self.keys("y")

        def dos_prompt(frame):
            # Quake exits to a red credits screen with a low-contrast
            # black DOS prompt just below the credits. Isolate that row.
            text = read_region(frame, "crop=iw*0.23:ih*0.035:iw*0.12:ih*0.88,"
                                      "extractplanes=r,negate,scale=900:-1", 7)
            if r"c:\marks\quakes>" in "".join(text.lower().split()):
                return {"prompt": "C:\\MARKS\\QUAKES>"}
            return None

        self.record("quake_return_to_dos", self.wait_for("quake-return-to-dos", dos_prompt, 35))
        self.dos_command("cls")
        self.dos_command(r"type id1\qconsole.log")

        def read(frame):
            text = tesseract(frame, 6)
            (self.args.out / "quake-qconsole-ocr.txt").write_text(text)
            return timedemo_result(text)

        score = self.wait_for("quake-demo1", read, 35)
        self.record("quake_demo1", {**score, "command": QUAKE_COMMAND})
        self.stop("quake_stop")

    def run(self, model, native=False):
        installed = self.cli("core-install", str(self.args.package))
        require(installed.get("package_id") == self.package, "installed pc386 package ID mismatch")
        game = self.entry("pmode")
        self.boot(game, "freedos")
        marker = str(secrets.randbelow(89999999) + 10000000)

        def read_marker(frame):
            content = tesseract(frame, 11)
            return {"value": marker} if marker in {line.strip() for line in content.splitlines()} else None

        self.dos_command(f"echo {marker} > feshil.txt")
        self.dos_command("type feshil.txt")
        self.record("save_before_stop", self.wait_for("save-before-stop", read_marker, 15))
        self.doom("doom", native)
        abandoned = self.start_capture("live_at_core_stop") if native else None
        self.stop("doom_stop")
        if native:
            require(not self.readers("after-core-stop").strip(), "reader still holds mappings after core Stop")
            require(not (self.args.recordings / f"pc386-{abandoned}.mkv").exists(),
                    "interrupted generation published a recording")
            self.record("capture_retired_by_core_stop", {"capture_id": abandoned, "generation": self.generation})
        self.boot(game, "freedos_relaunch")
        self.dos_command("type feshil.txt")
        self.record("save_relaunch", self.wait_for("save-relaunch", read_marker, 30))
        if native:
            rc, stale, reply = self.host.cli("recording", "status", abandoned)
            require(rc != 0 and not stale.get("filename") and not self.readers("after-relaunch").strip(),
                    f"new generation admitted the old capture or retained its mappings: {reply}")
            self.record("relaunch_rejected_old_capture", {"old_capture_id": abandoned, "generation": self.generation})
            self.doom("doom_relaunch", native)
        self.stop("freedos_stop")
        if model == "486dx":
            self.quake()


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--preflight", action="store_true")
    parser.add_argument("--package", type=Path, required=True)
    parser.add_argument("--head", required=True)
    parser.add_argument("--slug", required=True)
    parser.add_argument("--drives", type=Path, required=True)
    parser.add_argument("--api")
    parser.add_argument("--fogcast")
    parser.add_argument("--target-id")
    parser.add_argument("--out", type=Path)
    parser.add_argument("--video", default="/dev/v4l/by-id/fes-ms2109-hil")
    parser.add_argument("--recordings", type=Path)
    parser.add_argument("--kssh", default="/home/deano/lander-hilq/kits/kssh")
    args = parser.parse_args()
    model, native = package_contract(args.package, args.head, args.slug)
    if args.preflight:
        preflight(args.drives, model)
        if native:
            require(shutil.which("ffprobe"), "native capture requires ffprobe")
        print(f"pinned DE25 {model} fixtures verified")
        return 0
    if not (args.api and args.fogcast and args.out and args.target_id):
        parser.error("execution requires --api, --fogcast, --target-id and --out")
    if native and (not args.recordings or not args.recordings.is_dir()):
        parser.error("native capture requires this run's private FogCast recording directory")
    receipt = {"kit": "D25", "head": args.head, "package_id": args.package.stem,
               "model": model, "checks": {}, "pass": False}
    smoke = Smoke(args, receipt)
    try:
        smoke.run(model, native)
        receipt["pass"] = True
    except Exception as exc:
        receipt["error"] = str(exc)
        print(f"pc386 HIL failed: {exc}", flush=True)
        if native and smoke.launched:
            try:
                reply = subprocess.run(
                    [args.kssh, "D25", 'grep -E "/v1/session/recording|pc386-capture-v1|pc386 capture:|operation=capture" '
                     '/run/fogcast/software/supervisor.log | tail -n 50'],
                    text=True, capture_output=True, timeout=15, check=True)
                (args.out / "capture-failure-target.txt").write_text(reply.stdout)
            except (OSError, subprocess.SubprocessError) as error:
                print(f"could not retain capture diagnostics: {error}", flush=True)
    finally:
        if smoke.launched:
            try:
                smoke.stop("cleanup_stop")
            except Exception as exc:
                receipt["cleanup_error"] = str(exc)
                print(f"pc386 HIL cleanup failed: {exc}", flush=True)
        (args.out / "result.json").write_text(json.dumps(receipt, indent=2) + "\n")
    return 0 if receipt["pass"] else 1


if __name__ == "__main__":
    raise SystemExit(main())
