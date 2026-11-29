"""Build private diagnostic media and verify the retail BIOS boots its payload."""

import argparse
import hashlib
import os
from pathlib import Path
import subprocess
import tempfile


SECTOR = 2048
HIGH_DENSITY_LBA = 45000
PAYLOAD_LBA = 450000
BIOS_SHA256 = "fa3d4fc69c9cc7435c2e03fdc082dce620331ed63f9cd66927a114e80af2e2b6"


def make_image(bios, payload, stage, iso_tool, output):
    # The BIOS checks the license block and region symbols before handing off
    # to the disc's bootstrap. Take them from the caller's exact retail ROM.
    header = bytearray(16 * SECTOR)
    fields = (
        (0x00, 16, b"SEGA SEGAKATANA"), (0x10, 16, b"SEGA ENTERPRISES"),
        (0x20, 16, b"0000 GD-ROM1/1"), (0x30, 8, b"J"),
        (0x38, 8, b"0000000"), (0x40, 16, b"FES-00001 V1.000"),
        (0x50, 16, b"20261129"), (0x60, 16, b"DIAG.BIN"),
        (0x70, 16, b"FES"), (0x80, 128, b"FES SH-4 DISC BOOT DIAGNOSTIC"),
    )
    for start, width, value in fields:
        header[start:start + width] = value.ljust(width)
    header[0x300:0x3800] = bios[0x8000:0xb500]
    if not 0 < len(stage) <= len(header) - 0x3800:
        raise ValueError("Invalid bootstrap size")
    header[0x3800:0x3800 + len(stage)] = stage

    with tempfile.TemporaryDirectory(dir=output.parent) as temporary:
        work = Path(temporary)
        files = work / "files"
        files.mkdir()
        (files / "DIAG.BIN").write_bytes(payload)
        iso = work / "high-density.iso"
        subprocess.run([iso_tool, "-quiet", "-C", f"0,{HIGH_DENSITY_LBA}",
                        "-V", "FES_DIAGNOSTIC", "-o", iso, files], check=True)
        filesystem = bytearray(iso.read_bytes())
    pvd = len(header)
    if filesystem[pvd:pvd + 7] != b"\x01CD001\x01":
        raise ValueError("Missing ISO 9660 primary volume descriptor")
    root_lba = int.from_bytes(filesystem[pvd + 158:pvd + 162], "little")
    directory = (root_lba - HIGH_DENSITY_LBA) * SECTOR
    entry = directory
    while entry < directory + SECTOR and filesystem[entry]:
        name_length = filesystem[entry + 32]
        name = filesystem[entry + 33:entry + 33 + name_length]
        if name == b"DIAG.BIN;1":
            break
        entry += filesystem[entry]
    else:
        raise ValueError("Missing DIAG.BIN entry in the disc root")

    # The retail BIOS requires GD-ROM boot files in the outer part of the disc.
    # Keep the directory and volume descriptors near the start of track 3.
    old_lba = int.from_bytes(filesystem[entry + 2:entry + 6], "little")
    old_offset = (old_lba - HIGH_DENSITY_LBA) * SECTOR
    if filesystem[old_offset:old_offset + len(payload)] != payload:
        raise ValueError("Unexpected bytes in the ISO payload extent")
    filesystem[old_offset:old_offset + len(payload)] = bytes(len(payload))
    sectors = (len(payload) + SECTOR - 1) // SECTOR
    volume_size = PAYLOAD_LBA + sectors
    for offset, value in ((entry + 2, PAYLOAD_LBA), (pvd + 80, volume_size)):
        filesystem[offset:offset + 8] = value.to_bytes(4, "little") + value.to_bytes(4, "big")

    with output.open("wb") as media:
        media.write(header)
        media.seek(HIGH_DENSITY_LBA * SECTOR)
        media.write(header)
        media.write(filesystem[len(header):])
        media.seek(PAYLOAD_LBA * SECTOR)
        media.write(payload.ljust(sectors * SECTOR, b"\0"))


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("build", type=Path)
    parser.add_argument("bios", type=Path)
    parser.add_argument("--iso-tool", default="genisoimage")
    parser.add_argument("--cycles", default="7000000000")
    args = parser.parse_args()
    build, bios = args.build.resolve(), args.bios.resolve()
    firmware = bios.read_bytes()
    if hashlib.sha256(firmware).hexdigest() != BIOS_SHA256:
        parser.error("the fixture requires the Japanese retail v1.004 BIOS")

    image = build / "gdrom-boot.img"
    payload = build / "gdrom_boot_payload.bin"
    make_image(firmware, payload.read_bytes(), (build / "gdrom_bootstrap.bin").read_bytes(),
               args.iso_tool, image)
    model = build / "bios-lpddr4"
    env = {**os.environ, "BIOS_GDROM_IMAGE": str(image), "BIOS_GDROM_HIGH_DENSITY": "1",
           "BIOS_GDROM_TRACE": "1", "BIOS_BOOT_PAYLOAD": str(payload), "BIOS_FRAMES": "0"}
    status = subprocess.run([model / "Vfes_de25_dreamcast_system", bios, args.cycles],
                            cwd=model, env=env, check=False)
    raise SystemExit(status.returncode)


if __name__ == "__main__":
    main()
