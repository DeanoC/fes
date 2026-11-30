# DE25-Nano Dreamcast LPDDR4 diagnostic

The combined SH-4 and Holly RTL uses the first 8 MiB of FPGA-side LPDDR4
bank B for texture reads, framebuffer writes, SH-4 PIO, and PVR DMA. Direct
TA texture uploads join the same port and use the aperture selected by
LMMODE. The 64-bit aperture interleaves four-byte words from the two Dreamcast
banks. The 32-bit aperture places those banks end to end. Both views share
the same LPDDR4 bytes. The upper half of each aperture reads as all ones
and discards writes.

The adapter issues one aligned 256-bit AXI beat per PVR request. It preserves
the byte strobes, handles independent address and data handshakes, and
completes a write after the AXI write response. It reports AXI errors through
a sticky fault. The FPGA-only board diagnostic uses the pinned Terasic B
pin map, EMIF memory and PHY settings, and calibration sequence. An I/O PLL
drives the SH-4 core at 200 MHz and Holly, the external bus, and the AXI
user port at 100 MHz from CLOCK0_50. The board loader configuration uses
one-hot SH-4 execution stages to reduce feedback through the state decoder.
Bus transfers occur on the shared
rising edge. A divide-by-two enable supplies the 50 MHz peripheral tick. The calibration
register port uses CLOCK0_50. The core starts after calibration and controller
readiness. The SH-4 and Holly arbitrate for one AXI master, alternating when both have a
pending request. The headless board top gives unused external device inputs
idle values. The system simulation still exposes these interfaces to the
peripheral models.

| Contents | SH-4 physical address | LPDDR4 bank B byte offset |
| --- | --- | --- |
| Video RAM, 8 MiB | Two PVR apertures described above | `0x0000000` |
| BIOS ROM, 2 MiB | `0x00000000` | `0x0800000` |
| Settings flash, 128 KiB | `0x00200000` | `0x0a00000` |
| Work RAM, 16 MiB | `0x0c000000` (mirrored through `0x0fffffff`) | `0x1000000` |

The simulator preloads BIOS and settings bytes into the LPDDR4 model before
reset release. Fetches, settings reads, byte programming, erases, and RAM reads
and writes pass through RTL. The BIOS window ignores writes. The flash command
decoder preserves the protected factory sector. Settings live in volatile
LPDDR4 for the session.

```sh
make -C sources/misteross/boards/de25nano/dreamcast sim fit
```

The simulator runs the same PVR and AXI adapter RTL against a functional
256-bit user-port model that independently stalls the AXI channels. Run
`make test-readback` in this directory with GNU SH-4 binutils installed. Set
`CROSS_COMPILE` if the tools have a different prefix. The test checks that
the SH-4 guest reaches its pass loop after checking RAM mirrors, ROM write protection, NOR programming, sector and chip
erase, and both VRAM aliases with byte strobes at the end of the 8 MiB window. Captured-frame guests may submit TA packets, upload textures
by channel-2 DMA, and use `BIOS_FRAMES` and `BIOS_FRAME_OUT` to record and verify
framebuffer output.

## Headless board readback

The JTAG-to-Avalon master stages the diagnostic ROM and settings in bank B
after LPDDR4 calibration. The SH-4 remains in reset until the host verifies
both images and the cleared result word. After launch, JTAG can read firmware
and work RAM. The readback guest writes `0x44435244` to SH-4 address
`0xac040000` after its RAM, flash and VRAM checks pass.

Use `make test-loader` to exercise staging, reset release, and the guest result
through the board loader and the simulated LPDDR4 interface. It withdraws
Avalon requests after AXI accepts a write or read address, checks that the next
request gets its own response, and retries across calibration loss and EMIF
controller reset. After calibration recovers, the guest stays in reset until
another launch command. The test checks that host writes cannot change
firmware or the result after launch. Use `make readback-images` to assemble the
standalone inputs for System Console.

On the claimed board, link System Console to the loaded diagnostic and select
its `loader_jtag` master service. Pass the exact service path from the linked
design and the two files from `readback-images`.

```tcl
source /absolute/path/to/dreamcast/boot.tcl
puts [de25dreamcast::readback $loader_service /absolute/build/vram_readback.bin /absolute/build/readback-flash.bin]
```

Set `VENDOR_ARCHIVE` to the locked Terasic ZIP if it is stored elsewhere.
The board build keeps the generated project, version, Quartus logs and reports
under `BUILD_DIR`. Use TimeQuest's setup and hold results for the clock target.

## Managed HPS-first build

Use `make fit-managed` from a clean commit to fit the Dreamcast diagnostic
alongside the regular DE25 MENU and its HPS boot and scanout logic. Linux uses
the existing MENU interfaces. The Dreamcast bus and JTAG loader reach only
FPGA-side LPDDR4 bank B. The HPS and its Linux-managed DMA routes come from
the standard managed shell.

The build retains the fitted SOF, HPS-first split, core RBF and reports under
`BUILD_DIR/fit-managed/managed/combined/hps`. With `MANAGED_PACKAGE=1` and
`BUILD_DIR` inside `sources/misteross`, the standard MENU timing and signoff
gate controls export of the private diagnostic package. The Kit D25 trial
loads that package through the volatile MENU path and verifies return to the
recorded baseline.

The sidecar signoff review binds the JTAG and calibration reset inventories,
their recovery and removal at all four corners, and the Bank B hard-IP
setup and hold reports to the fitted database. The review also checks the
listed calibration and divider advisories against their compiled sources.
Changed rows and unreviewed findings block package export.
Retail GDI boot also requires board endpoints for the BIOS and GD-ROM path.
