// SPDX-License-Identifier: GPL-2.0-or-later
// Memory and capture clocks for one SDRAM rate. A build selects the rate with
// RAM_MHZ and the matching RAM_MHZ_<n> macro; every rate is its own build,
// because the controller's timing is fixed at elaboration. The PLL stays one
// instance, ram_clock.pll, whatever the rate: the producer's evidence check
// finds it by that name.
//
// The capture clock's phase is fes_sdram_de10's read return (15 ns; 14.7 ns
// for the Etron -6 at 167 MHz) modulo
// the memory clock period, so the pad samples at the centre of the chip's
// read window. At 120 MHz that phase (6667 ps) is moved back to 5333 ps to
// keep a 3 ns hop to the controller. The PHY fails elaboration if CAPTURE_PS
// disagrees.
`ifdef RAM_MHZ_50
`define RAM_PLL_MHZ 50
`define RAM_PLL_FREQ "50.0 MHz"
`define RAM_PLL_CAPTURE "15000 ps"
`define RAM_PLL_CAPTURE_PS 15000
`elsif RAM_MHZ_120
`define RAM_PLL_MHZ 120
`define RAM_PLL_FREQ "120.0 MHz"
`define RAM_PLL_CAPTURE "5333 ps"
`define RAM_PLL_CAPTURE_PS 5333
`elsif RAM_MHZ_133
`define RAM_PLL_MHZ 133
`define RAM_PLL_FREQ "133.333333 MHz"
`define RAM_PLL_CAPTURE "0 ps"
`define RAM_PLL_CAPTURE_PS 0
`elsif RAM_MHZ_143
`define RAM_PLL_MHZ 143
`define RAM_PLL_FREQ "142.857142 MHz"
`define RAM_PLL_CAPTURE "1000 ps"
`define RAM_PLL_CAPTURE_PS 1000
`elsif RAM_MHZ_167
`define RAM_PLL_MHZ 167
`define RAM_PLL_FREQ "166.666666 MHz"
`define RAM_PLL_CAPTURE "2700 ps"
`define RAM_PLL_CAPTURE_PS 2700
`elsif RAM_MHZ_100
`define RAM_PLL_MHZ 100
`define RAM_PLL_FREQ "100.0 MHz"
`define RAM_PLL_CAPTURE "5000 ps"
`define RAM_PLL_CAPTURE_PS 5000
`endif
module ram_pll #(
    parameter integer MHZ = 100,
    parameter integer CAPTURE_PS = 5000
) (
    input wire refclk,
    input wire rst,
    output wire outclk_mem,
    output wire outclk_cap,
    output wire locked
);
    wire [1:0] clocks;
    assign outclk_mem = clocks[0];
    assign outclk_cap = clocks[1];
    altera_pll #(
        .reference_clock_frequency("50.0 MHz"),
        .number_of_clocks(2),
        .output_clock_frequency0(`RAM_PLL_FREQ),
        .output_clock_frequency1(`RAM_PLL_FREQ),
        .phase_shift0("0 ps"),
        .phase_shift1(`RAM_PLL_CAPTURE),
        .duty_cycle0(50),
        .duty_cycle1(50),
        .operation_mode("direct"),
        .fractional_vco_multiplier("false")
    ) pll (
        .refclk(refclk), .rst(rst), .outclk(clocks), .locked(locked)
    );
    // The rate macro must agree with RAM_MHZ, and its capture phase with the
// one top.v gives the PHY: fail elaboration otherwise.
    generate
        if (MHZ != `RAM_PLL_MHZ) begin : rate_mismatch
            ram_mhz_macro_mismatch mismatch ();
        end
        if (CAPTURE_PS != `RAM_PLL_CAPTURE_PS) begin : capture_mismatch
            ram_pll_capture_mismatch mismatch ();
        end
    endgenerate
endmodule
