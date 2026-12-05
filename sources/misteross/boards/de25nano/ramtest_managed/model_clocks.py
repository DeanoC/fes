"""Each DE25 RAM tester model's machine clock, and the reviewed pins that go with it.

The tester owns its machine PLL per model, so a model can test the board SDRAM
at another rate (#2451 S3). Today's one model, sdram, runs the board's shared
machine clock: its PLL IP is machine/machine_pll.ip byte for byte, and its
board top, generated parent and design are the shared PLL's.

For each model:
- hz and mhz: output 0, the machine clock, in Hz and to six decimals.
- audio_mhz: output 1, the audio master clock.
- pll_ip and pll_ip_sha256: the model's PLL IP (ramtest_managed/<pll_ip>).
  scanout/audio_reference.py reviews the audio master against this digest.
- pll_outputs: the PLL outputs the board top wires beside the audio, as
  machine/board.py writes them; empty while the model takes no SDRAM clock.
- parent_sha256: the reviewed digest of the Qsys peripheral-subsystem parent
  the model generates. The shared FIFO reset derivation checks it.

ramtest_managed/build.py and scanout/audio_reference.py both read this file,
which is in the RAM tester's source closure only. It holds data alone, so
either can load it by path.
"""

MODEL_CLOCKS = {
    # The shared machine clock: 50 MHz x 188/15 / 12 and / 51.
    "sdram": {"hz": 52222222, "mhz": "52.222222", "audio_mhz": "12.287582",
              "pll_ip": "machine_pll_sdram.ip",
              "pll_ip_sha256": "52890ca22dea5743d009dc5a10035918b54565cd9886c0c201a8022019a8d4b4",
              "pll_outputs": "",
              # Same clock, ports, bridges and reset graph as the Spectrum component.
              "parent_sha256": "a08edf0b098e0ddb583a98963efa6bcce1735fc41a0a28c4a9019e2eb27f1ca8"},
}
