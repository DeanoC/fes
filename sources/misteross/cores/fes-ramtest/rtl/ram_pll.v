// SPDX-License-Identifier: GPL-2.0-or-later
// Memory and capture clocks for one SDRAM rate. A build selects the rate with
// MHZ (top.v's RAM_MHZ); every rate is its own build, because the
// controller's timing is fixed at elaboration.
//
// The capture clock is the memory clock shifted by half a period: it rises
// with SDRAM_CLK, which the PHY forwards from the memory clock's falling edge.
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
`define RAM_PLL(FREQ, CAPTURE_PHASE) \
    altera_pll #( \
        .reference_clock_frequency("50.0 MHz"), \
        .number_of_clocks(2), \
        .output_clock_frequency0(FREQ), \
        .output_clock_frequency1(FREQ), \
        .phase_shift0("0 ps"), \
        .phase_shift1(CAPTURE_PHASE), \
        .duty_cycle0(50), \
        .duty_cycle1(50), \
        .operation_mode("direct"), \
        .fractional_vco_multiplier("false") \
    ) pll ( \
        .refclk(refclk), .rst(rst), .outclk(clocks), .locked(locked) \
    );
    generate
        if (MHZ == 50) begin : rate_50
            `RAM_PLL("50.0 MHz", "10000 ps")
        end else if (MHZ == 100) begin : rate_100
            `RAM_PLL("100.0 MHz", "5000 ps")
        end else if (MHZ == 120) begin : rate_120
            `RAM_PLL("120.0 MHz", "4167 ps")
        end else if (MHZ == 133) begin : rate_133
            `RAM_PLL("133.333333 MHz", "3750 ps")
        end else if (MHZ == 143) begin : rate_143
            `RAM_PLL("142.857142 MHz", "3500 ps")
        end else if (MHZ == 167) begin : rate_167
            `RAM_PLL("166.666666 MHz", "3000 ps")
        end else begin : unsupported_rate
            // No PLL setting for this rate: fail elaboration.
            unsupported_ram_mhz unsupported ();
        end
    endgenerate
`undef RAM_PLL
endmodule
