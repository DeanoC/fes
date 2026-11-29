# fes_sdram area band: method, fixed before measurement

Deano, 29 November 2026: re-take the S1 area baseline with the producer's
locked Yosys, set the band from repeated runs with the spread recorded, and
judge changes against it. This file was committed before any of the
measurements it governs.

**Why.** The S1 ceilings are one measurement plus 5%, taken with a different
build of Yosys. With the locked Yosys `d273c1cb`, edits that change no logic
(comment lines) move the mapped LUT count by about 10, as large as that 5%
margin.

**Tool.** The `fes.ramtest` lock's Yosys `d273c1cb`, `synth_intel_alm -family
cyclonev`, the module alone, out of context. The five S1 configurations and
their parameter sets are in `area.json`.

**Spread.** Each source is measured as ten variants: the file with k blank
comment lines inserted before the module header, k = 0..9. This changes only
source line numbers, which is what moved the counts.

**Band.** For each configuration, the ceiling is the largest count over main's
ten variants, plus 5%, rounded up, for LUTs and FFs separately.

**Judging a change.** A change passes a configuration when its median over
the same ten variants is at or under that ceiling, for LUTs and FFs. Growth
fails, shrinkage passes. Every variant's counts are recorded.
