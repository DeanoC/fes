# DE25 Pentium-class execution core

This is the development source for a separate DE25-Nano PC, with DOS Quake 1.06 and Screamer as the first workloads. It has an in-order U/V integer engine and an independently scheduled x87. Its software target is P100-class game performance. The acceptance test is two complete 969-frame Quake `timedemo demo1` runs, each at least 20 FPS at 320×200 with verified Sound Blaster effects. A muted run is a control. The earlier 486DX measures 11.6 FPS audible and 12.0 FPS muted on J8G. [Hardware control record](../../../../docs/validation/2026-12-02-de25-pcp5-quake-control/summary.md)

## Execution and machine interfaces

* `pcp5_boot16` executes from the x86 reset vector, takes the BIOS far jump, uses the real-mode segment bases, and enters 32-bit code through checked GDT descriptors. It shares the eight GPRs and EFLAGS with the fast path. The flat-engine handover requires protected-mode ring zero, flat CS/DS/ES/SS and paging disabled. The scalar sequencer implements real-mode software INT, external PIC interrupts, IRET, and the word and dword flag and register-stack operations used by the BIOS. The motherboard returns a vector over its held INTA handshake. STI and SS loads delay a pending interrupt through the next instruction. Protected-mode interrupt and exception delivery, paging and the remaining DOS/DPMI instruction paths are still open.
* `pcp5_uv` decodes up to two adjacent original 32-bit x86 instructions and issues them in order. V can take a simple integer operation, a memory operand or a direct conditional branch. Dependencies, byte-register aliases, flags, control transfers, and the single shared data port limit pairing. U's flags can feed V. Faults retain the offending instruction address. A U store that modifies the following V instruction suppresses pairing. The AT integration also suppresses pairing when A20 masking could alias two linear addresses.
* `pcp5_fp` dispatches masked x87 operations into the shared extended-precision arithmetic and rounding pipeline. Eight outstanding slots maintain status in issue order while independent arithmetic and integer work proceeds. FXCH exchanges stack names. The current machine-code decoder handles the renderer's m32real loads, common register arithmetic, integer conversions and masked FST/FSTP m32real stores. These stores handle empty-stack results, the four rounding modes, and faults before a pop. Other unimplemented encodings and unmasked arithmetic stop at their instruction boundary.
* `pcp5_at_cpu` connects the engine to `pcp5_at_memory`. The memory unit folds the reset alias, applies the CPU's A20 mask, protects the ROM ranges, sends uncached VGA accesses on the native 32-bit port with byte enables, and arbitrates Sound Blaster DMA with CPU accesses. Writes invalidate cached instructions and lookahead. A write-through data hit updates the resident bytes. The cache has 8 KiB of instructions and 16 KiB of data and a 128-bit, single-beat Avalon interface. The current bridge models 16 MiB of guest RAM. It exposes unsupported instruction fetch from the VGA aperture explicitly.
* The lean simulated motherboard omits the floppy subsystem and the LIM EMS expansion. It retains ATA, RTC/CMOS, PIC, PIT, keyboard/mouse and A20, VGA, Sound Blaster DMA/IRQ, OPL2, and the existing board DDR window. The FPGA resource experiment also includes the managed display and HDMI path. [Board configurations and fit commands](../../boards/de25nano/pcp5/README.md)

## Reproduce the checks

Run these from `sources/misteross`. The first command needs a C++ compiler, make and Verilator. The optional oracle uses the project's pinned Bochs sources configured as a pre-MMX Pentium.

```sh
make sim-fes-pcp5
make -C cores/fes-pcp5 bochs-lockstep BOCHS_ARGS=--download
make -C cores/fes-pcp5 bochs-lockstep BOCHS_ARGS='--download --boot --boot-disk'
make -C cores/fes-pcp5 bochs-lockstep BOCHS_ARGS=--kernel
make -C cores/fes-pcp5 bochs-lockstep BOCHS_ARGS=--fp32
make -C cores/fes-pcp5 bochs-lockstep BOCHS_ARGS=--compare
make -C cores/fes-pcp5 quake-span quake-at-span QUAKE_EXE=/path/to/QUAKE.EXE
python3 cores/fes-pcp5/sim/at_system.py --build-only
python3 cores/fes-pcp5/sim/at_system.py --clock bringup --download
```

`make -C cores/fes-pcp5 at-irq` runs a guest that programs the original AT 8259, takes two IRQ0 edges through the ISA acknowledge sequence, sends EOIs and returns through IRET. The same test checks delayed memory and I/O, held INTR and INTA, reset, and interrupt shadows through the first protected-mode instruction. The Bochs boot oracle separately checks word and dword PUSHF/POPF, including segment-limit faults. Its AT port test follows 18 original IN/OUT instructions through 40 device cycles, including a VGA indexed-register word write and ATA IDENTIFY readback. The scalar CPU also executes string port I/O, including the ATA BIOS’s repeated 16-bit data reads. Protected-mode I/O privilege checks remain open.

`quake-span` verifies the executable SHA-256 and executes two original eight-pixel span segments. It checks the pixels, guard bytes and integer retirement counts in both configurations. With a zero-wait data port, 222 retired instructions take 291 scalar clocks or 234 paired clocks. The first cold-cache implementation took 773 or 709 clocks under a three-clock read return and periodic wait requests. Registering the RAM response to break a measured timing path took 863 or 801. Updating resident bytes on write-through hits reduced this to 806 or 751. Keeping a conflicting store miss from evicting a resident data line reduced it further to 701 or 667. Choose the configuration using both its **routed** clock and its workload clocks. These measurements cover 16 pixels.

The `quake-at-span` target includes the AT address translation and RAM arbitration used by the board. Both CPU modes start on the same modeled Avalon phase. The sampler checks all 222 retirements, the registers, x87 state, memory and pixel guards. Moving the cache line lookup into arbitration reduced clocks without changing the 44 reads and 42 write beats in either mode.

| Modeled Avalon wait, read data three clocks later | Before, scalar / paired | Early lookup, scalar / paired |
| --- | ---: | ---: |
| Two wait clocks per seven | 801 / 744 | 742 / 716 |
| One wait clock per five | 765 / 722 | 706 / 668 |

At `e909c70714`, the VGA bridge sends a 32-bit aligned write as one request. Byte and word writes retain their lane enables, and accesses spanning two words preserve byte order. A mode 13h host simulation compared mixed-width transfers against byte-sequenced Bochs VGA. All 256 KiB of video RAM and all pixels of the logical 320×200 image matched. Scanout recorded one underflow during mode programming, then zero additional underflows and zero dropped frames during the comparison.

The machine simulator delivers the locked FreeDOS disk through the managed mailbox and executes the original system BIOS, VGA option ROM, MBR, FAT16 partition loader and kernel on the lean AT motherboard. Its independent Pentium oracle matched 4,512,754 instructions through kernel relocation, including all 68,386 bytes of `KERNEL.SYS` in guest RAM. The VGA differential probe separately compares all 256 KiB of physical planes with Bochs and checks the write-protected option ROM signature. [Inputs and boot checkpoints](../../../../docs/validation/2026-12-02-pcp5-boot-reference/summary.md)

The whole-board simulator defaults to the 61.437908 MHz bring-up clock. Use `--clock performance` for the 111.904762 MHz target. At 61.437908 MHz, revision `64dd21ffb6` displayed the FreeDOS build-2046 kernel banner, then stopped on `RET 2` at `8FD3:C717`. The current scalar instruction boundary is visible as a nonzero simulator exit. A complete 20 FPS timedemo at the bring-up clock would allow about 3.07 million machine clocks per frame. Hardware acceptance uses the measured whole-demo score.

## Remaining game milestones

1. Boot the locked ATA disk to a FreeDOS prompt on the complete motherboard. Compare new scalar instructions and interrupt frames with the Pentium oracle as firmware exercises them.
2. Run the benchmark disk’s CWSDPMI and the original DJGPP go32 v2 Quake executable through a complete demo. This needs protected-mode interrupt and exception delivery, the memory and I/O widths the guest uses, and the remaining integer and x87 operations. Check the final score, framebuffer activity and digital sound.
3. Fit and seal the executable board under the normal DE25 timing gates. Compare routed clock and whole-demo cycles when selecting the integer pairing and cache configuration.
4. Run the sealed package on J8G. The acceptance driver measures two fresh audible demos and a muted control, captures the HDMI output, reads the scores from the saved disks and verifies the kit restore. [Benchmark protocol](../../../../docs/validation/2026-12-02-de25-pcp5-quake-control/summary.md)

## What the shell costs

At the same Quartus Pro 26.3 seed and 111.904762 MHz constraint, removing EMS, the floppy controller and its verifier reduced the shell from 17,313.5 to 16,328.2 ALMs. It saved 2 M20Ks and 1 DSP and retained positive machine setup slack. The saving is for the combined configuration. Both builds already omit the old 486 execution engine and its 32 KiB read cache. The P5 runs without the older CPU speed governor. The fitted motherboard includes BIOS ROM, VGA, digital sound, FM, ATA and the AT devices; the enclosing DE25 platform supplies managed memory and display. Quake uses the Sound Blaster digital path. OPL2 stays for FM music in other DOS games. [Full and lean shell receipts](../../boards/de25nano/pcp5/measurements)

The lean shell-only fitter assigned 8,993.8 ALMs to the AT system hierarchy, including firmware and the diagnostic CPU port driver. The remaining 7,334.4 belong to the surrounding board logic. Its display hierarchy accounts for 1,444.6 ALMs. The hierarchy includes its children, so these figures cannot be added to the whole-board total. The fitter flattened most AT devices together; only the matched removal gives a measured saving for EMS and floppy.

The fitted DE25 motherboard already reduces the second AT DMA controller to its register interface. The reset BIOS clears it, selects cascade mode and unmasks channel 4. The first controller supplies the DMA channel 1 transfers measured in audible Quake. CGA graphics, the PC speaker and Sound Blaster recording are candidates for separate measurements. The Quake control records video mode and digital sound, and does not trace every guest port access. Individual P5 area savings for those functions remain unmeasured. [DE25 DMA registers](../../boards/de25nano/pc386/pc386_dma2_registers.sv) · [BIOS POST](../fes-pc386/firmware/rombios/rombios.c) · [Quake sound measurements](../../../../docs/validation/2026-12-02-de25-pcp5-quake-control/summary.md)

In the original matched execution-slice fit, the scalar build used 26,636.3 ALMs and missed setup by 7.907 ns. Enabling U/V gave 28,572.6 ALMs and a 15.183 ns setup miss. Registering the data-cache response reduced the paired setup miss to 9.195 ns and the footprint to 28,076.4 ALMs. Each of these fits used the full device shell and a synthetic boundary for the remaining motherboard connections. The executable lean board at `6f135359d6` used 27,784.5 of 46,800 ALMs, 121 M20Ks and 29 DSPs. It missed the 111.905 MHz setup constraint by 7.534 ns. The second executable fit at `dd158c082d` used 28,680.9 ALMs, 122 M20Ks and 29 DSPs. Setup missed by 5.427 ns. The path runs from the scalar instruction pointer through operand selection and back into fetch alignment. At `fb9e9b34fa` the integrated board used 30,809 ALMs, 123 M20Ks and 29 DSPs. It missed setup by 7.285 ns with the critical path in U/V decode, pairing and cache lookup. Isolating the cache lookup address on that board reduced the fit to 29,464.4 ALMs and the setup miss to 5.688 ns. The limiting path moved from the AT memory read result through scalar arithmetic and fetch alignment to integer decode. [Quartus measurements and inputs](../../boards/de25nano/pcp5/README.md)

A QEMU Pentium control booted the same system and VGA ROMs to the FreeDOS prompt. On a private DOSBench disk it then ran the original Quake through CWSDPMI and completed all 969 frames of muted demo1. [Reference inputs, VGA readback and observed BIOS instructions](../../../../docs/validation/2026-12-02-pcp5-boot-reference/summary.md)

The second game workload replays original Screamer race instructions with their observed architectural inputs. In three windows the Pentium oracle agreed on 7,517 two-instruction retirements, including 4,005 pairs that forwarded flags. [Screamer validation and commands](../../../../docs/validation/2026-12-02-pcp5-screamer-pairing/summary.md)
