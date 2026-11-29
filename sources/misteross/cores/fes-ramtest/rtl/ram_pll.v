// SPDX-License-Identifier: GPL-2.0-or-later
// Memory and capture clocks for one SDRAM rate. A build selects the rate with
// RAM_MHZ and the matching RAM_MHZ_<n> macro; every rate is its own build,
// because the controller's timing is fixed at elaboration. The PLL stays one
// instance, ram_clock.pll, whatever the rate: the producer's evidence check
// finds it by that name.
//
// The capture clock is the memory clock shifted by half a period: it rises
// with SDRAM_CLK, which the PHY forwards from the memory clock's falling edge.
`ifdef RAM_MHZ_50
`define RAM_PLL_MHZ 50
`define RAM_PLL_FREQ "50.0 MHz"
`define RAM_PLL_CAPTURE "10000 ps"
`elsif RAM_MHZ_120
`define RAM_PLL_MHZ 120
`define RAM_PLL_FREQ "120.0 MHz"
`define RAM_PLL_CAPTURE "4167 ps"
`elsif RAM_MHZ_133
`define RAM_PLL_MHZ 133
`define RAM_PLL_FREQ "133.333333 MHz"
`define RAM_PLL_CAPTURE "3750 ps"
`elsif RAM_MHZ_143
`define RAM_PLL_MHZ 143
`define RAM_PLL_FREQ "142.857142 MHz"
`define RAM_PLL_CAPTURE "3500 ps"
`elsif RAM_MHZ_167
`define RAM_PLL_MHZ 167
`define RAM_PLL_FREQ "166.666666 MHz"
`define RAM_PLL_CAPTURE "3000 ps"
`elsif RAM_MHZ_100
`define RAM_PLL_MHZ 100
`define RAM_PLL_FREQ "100.0 MHz"
`define RAM_PLL_CAPTURE "5000 ps"
`endif
module ram_pll #(
    parameter integer MHZ = 100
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
    // The rate macro and RAM_MHZ must agree: fail elaboration otherwise.
    generate
        if (MHZ != `RAM_PLL_MHZ) begin : rate_mismatch
            ram_mhz_macro_mismatch mismatch ();
        end
    endgenerate
endmodule
