# Dreamcast Holly renderer

The opaque tile backend is the first part of a custom renderer for the
DE25-Nano. It stores one 32×32 tile in synchronous M20K RAM, with a 16-bit
RGB565 color and 24-bit unsigned reciprocal depth per pixel. Two registered
DSP multipliers evaluate the depth plane at a covered pixel. Coordinates
are tile-local integers from 0 through 31. The calculation is
`clamp(depth + x * dx + y * dy, 0, 0xffffff)` with signed 24-bit gradients.
A strictly greater depth replaces the stored pixel.

Commands use a ready/valid handshake. Operation 0 clears all pixels to the
given color and depth in 1,024 clocks. Issue a clear after reset before
using the tile. Operation 1 submits a covered fragment with constant color
and a depth plane. It uses one RAM read and takes four clocks between
accepted commands. Operation 2 reads a pixel. The read result stays valid
until accepted. The backend accepts one command at a time.

An ISP front end must supply coverage and interpolation coefficients.
Agilex 5 native FP32 DSPs are a candidate for triangle setup where their
rounding and precision match the PowerVR behavior. The current datapath
uses integer DSP mode. Texture sampling, additional depth modes, blending,
tile lists, and the framebuffer write path are future stages. The
diagnostic has no Dreamcast bus consumer yet.

```sh
make -C sources/misteross/cores/fes-common/rtl/holly test
make -C sources/misteross/cores/fes-common/rtl/holly fit
```

The fit uses the shared Quartus Pro lease and targets 200 MHz on
`A5EB013BB23BE4SCS`. The clock is the physical pin in the diagnostic. See
`out/holly/fit/output_files` for utilization and internal timing.
