"""Run the same store-queue and Maple guest from RAM or the retail disc."""
import argparse
import hashlib
import os
from pathlib import Path
import re
import struct
import subprocess
import tempfile
import time

from gdrom_boot_test import BIOS_SHA256, make_flash, make_image


def expected_frame(left):
    pixels = bytearray(640 * 480 * 2)
    for y in range(64):
        for x in range(64):
            color = 0x07ff if ((x // 16) ^ (y // 8)) & 1 else 0xffe0
            struct.pack_into("<H", pixels, ((128 + y) * 640 + left + x) * 2, color)
    return pixels


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("build", type=Path)
    parser.add_argument("--bios", type=Path, help="Cold boot the GDI with this Japanese v1.004 ROM")
    parser.add_argument("--iso-tool", default="genisoimage")
    args = parser.parse_args()
    build = args.build.resolve()
    payload = build / "gdrom_quad.bin"
    model = build / "bios-lpddr4"
    output = build / ("quad-disc" if args.bios else "quad-fast")
    output.mkdir(exist_ok=True)
    env = dict(os.environ, BIOS_FRAMES="0", BIOS_BOOT_PAYLOAD=str(payload))
    env.pop("BIOS_BOOT_FRAME", None)
    if args.bios:
        bios = args.bios.resolve()
        firmware = bios.read_bytes()
        if hashlib.sha256(firmware).hexdigest() != BIOS_SHA256:
            parser.error("the GDI fixture requires the Japanese retail v1.004 BIOS")
        image = output / "quad.gdi"
        flash = output / "flash.bin"
        make_image(firmware, payload.read_bytes(), (build / "gdrom_bootstrap.bin").read_bytes(),
                   args.iso_tool, image)
        flash.write_bytes(make_flash(2427285600))
        env.update(BIOS_GDROM_IMAGE=str(image), BIOS_GDROM_TRACE="1")
        boot = [bios, "8000000000", flash]
    else:
        env.pop("BIOS_GDROM_IMAGE", None)
        boot = [build / "gdrom_quad_start.bin", "60000000"]

    entered = pressed = False
    captures = []
    started = time.monotonic()
    with tempfile.TemporaryDirectory(dir=output) as temp:
        work = Path(temp)
        pad = work / "buttons"
        pad.write_text("0000\n")
        env.update(BIOS_MAPLE_BUTTONS=str(pad), BIOS_PAYLOAD_FRAME_OUT=str(work / "frame"))
        with subprocess.Popen([model / "Vfes_de25_dreamcast_system", *boot], cwd=model, env=env,
                              stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True) as proc:
            for line in proc.stdout:
                print(line, end="", flush=True)
                if line.startswith("Diagnostic payload entry at 8c010000"):
                    entered = True
                if entered and "buttons 0080, reply 0000ff7f" in line:
                    pressed = True
                match = re.match(r"RTL Holly frame (\d+):", line)
                if entered and match:
                    number = int(match[1])
                    captures.append(work / (f"frame.{number}" if number > 1 else "frame"))
                    if len(captures) == 1:
                        pending = work / "buttons.next"
                        pending.write_text("0080\n")
                        pending.replace(pad)
            if proc.wait() != 0 or len(captures) != 2 or not pressed:
                raise SystemExit("Guest did not complete two frames with an acknowledged Right press")
        for capture, left, name in zip(captures, (128, 160), ("before", "right")):
            pixels = capture.read_bytes()
            if pixels != expected_frame(left):
                raise SystemExit(f"{name} framebuffer differs from the expected checker at x={left}")
            (output / f"{name}.rgb565").write_bytes(pixels)
    print(f"PASS two 640x480 textured frames, Maple Right moved the quad 32 pixels "
          f"({time.monotonic() - started:.1f} seconds)")


if __name__ == "__main__":
    main()
