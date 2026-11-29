#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Emit an original DMG ROM-only HDMI and joypad diagnostic.

The MiSTer core's bundled fast boot ROM starts this cartridge. The cartridge
contains its own test graphics, a stereo square wave and two rows that display
the active-low direction and button groups. There are no external ROM assets.
"""
import argparse
from pathlib import Path


def diagnostic():
    code = bytearray()
    labels = {}
    branches = []

    def emit(*values):
        code.extend(values)

    def mark(name):
        labels[name] = len(code)

    def jr(opcode, label):
        emit(opcode, 0)
        branches.append((len(code) - 1, label))

    def ldh(port, value):
        emit(0x3E, value, 0xE0, port)

    emit(0xF3, 0x31, 0xFF, 0xDF)  # DI; LD SP,$DFFF
    emit(0xF0, 0x40, 0xCB, 0x7F)  # test LCD enable before waiting for VBlank
    jr(0x28, "lcd_off")
    mark("wait_lcd_off")
    emit(0xF0, 0x44, 0xFE, 144)
    jr(0x38, "wait_lcd_off")
    mark("lcd_off")
    ldh(0x40, 0)
    ldh(0x42, 0)
    ldh(0x43, 0)
    ldh(0x47, 0xE4)
    emit(0x21, 0x00, 0x80)  # LD HL,$8000
    tiles = (
        bytes([0, 0] * 8),
        bytes([0xFF, 0xFF] + [0x81, 0x81] * 6 + [0xFF, 0xFF]),
        bytes([0xFF, 0xFF] * 8),
        bytes([0x55, 0x00, 0xAA, 0xFF] * 4),
    )
    for tile in tiles:
        for byte in tile:
            emit(0x36, byte, 0x23)  # LD (HL),byte; INC HL

    emit(0x21, 0x00, 0x98, 0x01, 0x00, 0x04)  # HL=$9800, BC=$0400
    mark("clear_map")
    emit(0x36, 0, 0x23, 0x0B, 0x78, 0xB1)  # fill the whole map with tile 0
    jr(0x20, "clear_map")
    for row in range(2, 11):
        address = 0x9800 + row * 32 + 2
        emit(0x21, address & 255, address >> 8)
        for column in range(16):
            emit(0x36, 3 if (column ^ row) & 1 else 1, 0x23)

    ldh(0x40, 0x91)
    ldh(0x26, 0)
    ldh(0x26, 0x80)
    ldh(0x24, 0x77)
    ldh(0x25, 0x11)
    ldh(0x10, 0)
    ldh(0x11, 0x80)
    ldh(0x12, 0xA0)
    ldh(0x13, 0xD6)
    ldh(0x14, 0x86)  # duty 50%, about 440 Hz on both channels

    mark("wait_visible")
    emit(0xF0, 0x44, 0xFE, 144)
    jr(0x30, "wait_visible")
    mark("wait_vblank")
    emit(0xF0, 0x44, 0xFE, 144)
    jr(0x38, "wait_vblank")
    for group, address in ((0x20, 0x9986), (0x10, 0x99C6)):
        ldh(0, group)
        emit(0xF0, 0, 0xF0, 0, 0x4F)  # settle JOYP, then latch its pins in C
        emit(0x21, address & 255, address >> 8, 0x06, 4)
        mark(f"paint_{group}")
        emit(0x36, 1, 0xCB, 0x41)  # released outline; BIT 0,C
        jr(0x20, f"released_{group}")
        emit(0x36, 2)  # pressed solid tile
        mark(f"released_{group}")
        emit(0x23, 0x23, 0xCB, 0x39, 0x05)
        jr(0x20, f"paint_{group}")
    jr(0x18, "wait_visible")

    for offset, label in branches:
        relative = labels[label] - offset - 1
        assert -128 <= relative <= 127
        code[offset] = relative & 255

    rom = bytearray(32768)
    rom[0x100:0x104] = bytes([0x00, 0xC3, 0x50, 0x01])
    rom[0x134:0x13F] = b"FES DMG A/V"
    rom[0x14D] = (-sum(rom[0x134:0x14D]) - 25) & 255
    rom[0x150:0x150 + len(code)] = code
    checksum = sum(rom) & 65535
    rom[0x14E:0x150] = checksum.to_bytes(2, "big")
    return rom


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("output", type=Path)
    parser.parse_args().output.write_bytes(diagnostic())
