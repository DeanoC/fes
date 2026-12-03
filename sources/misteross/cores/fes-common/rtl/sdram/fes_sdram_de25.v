// SPDX-License-Identifier: GPL-2.0-or-later
// fes_sdram on the DE25-Nano's board SDRAM: the board PHY around the
// vendor-neutral scheduler.
//
// The board carries two IS42/45VM16320G chips on separate chip selects, with
// separate DQML/DQMH pins, so precharge-all and refresh go to both chips in
// one command (CS_BROADCAST=1) and the mask has its own pins. The parts are
// mobile SDRAM: CKE stays high through the power-up wait, and the extended
// mode register (BA=2) is programmed for full drive strength and all-bank
// self-refresh after the mode register.
//
// Clocking is the scheme the managed RAM tester has used at its 52.222 MHz
// machine clock: the SDRAM clock pin is the inverted controller clock, so the
// chips sample each command half a clock after the controller's command
// registers launch it, and read data is captured on the controller clock's
// falling edge, at the chip edge that ends the word. The controller's
// command registers drive the pins directly; the shell owns the DQ
// tristate (dq_o, dq_oe in, dq_i out).
//
// Read timing. Counting clk edges from the one that registers a READ in the
// controller (edge 0), the chip samples it at 0.5, launches the CAS-latency
// word tAC after chip edge CAS - 0.5 and holds it until tOH after chip edge
// CAS + 0.5. The falling-edge register samples at CAS + 0.5, and the
// controller takes it at edge CAS + 1: no extra PHY stage. The pin budget
// (tAC + output/board/input delays inside one clock, tOH against the clock's
// own delay) is the shell's timing constraint, not this file's.
//
// Timing defaults are the de25-board composite in parts.toml: the most
// demanding of the locked -5, -6 and -75 grades, until Kit D25's fitted
// grade is read. tests/test_fes_sdram_de25.py keeps them equal.
module fes_sdram_de25 #(
    parameter integer CLK_PS = 19148,
    parameter integer CAS = 2,
    parameter integer BURST = 1,
    parameter integer OPEN_ROW = 1,
    parameter integer BANK_LOW = 0,
    parameter integer REFRESH_POSTPONE = 4,
    parameter integer T_RCD_PS = 22500,
    parameter integer T_RP_PS = 22500,
    parameter integer T_RAS_PS = 45000,
    parameter integer T_RC_PS = 67500,
    parameter integer T_RRD_PS = 15000,
    parameter integer T_WR_PS = 15000,
    parameter integer T_RFC_PS = 80000,
    parameter integer T_MRD_PS = 0,
    parameter integer T_MRD_CK = 2,
    parameter integer T_REFI_PS = 7800000,
    parameter integer T_INIT_PS = 100000000,
    // Derived widths; do not override.
    parameter integer BURST_W = BURST == 8 ? 3 : BURST == 4 ? 2 : BURST == 2 ? 1 : 0,
    parameter integer ADDR_W = 1 + 13 + 2 + 10 - BURST_W,
    parameter integer DATA_W = 16 * BURST,
    parameter integer BE_W = 2 * BURST
) (
    input  wire              clk,
    input  wire              reset,
    output wire              ready,
    input  wire              req_valid,
    output wire              req_ready,
    input  wire              req_write,
    input  wire [ADDR_W-1:0] req_addr,
    input  wire [DATA_W-1:0] req_wdata,
    input  wire [BE_W-1:0]   req_be,
    output wire              rd_valid,
    output wire [DATA_W-1:0] rd_data,
    output wire              wr_ack,
    input  wire              stop,
    output wire              busy,
    output wire              dram_clk,
    output wire              dram_cke,
    output wire [12:0]       dram_addr,
    output wire [1:0]        dram_ba,
    output wire [1:0]        dram_cs_n,
    output wire [1:0]        dram_dqm,
    output wire              dram_ras_n,
    output wire              dram_cas_n,
    output wire              dram_we_n,
    input  wire [15:0]       dq_i,
    output wire [15:0]       dq_o,
    output wire              dq_oe
);
    // The falling-edge capture is the only stage between the command
    // registers and the controller's read input.
    localparam integer PHY_READ_EXTRA = 0;
    reg [15:0] dq_sample;
    (* async_reg = "true", altera_attribute = "-name SYNCHRONIZER_IDENTIFICATION FORCED_IF_ASYNCHRONOUS" *)
    reg reset_release_meta;
    (* async_reg = "true", altera_attribute = "-name SYNCHRONIZER_IDENTIFICATION FORCED_IF_ASYNCHRONOUS" *)
    reg controller_reset;
    always @(posedge clk or posedge reset) begin
        if (reset) begin
            reset_release_meta <= 1'b1;
            controller_reset <= 1'b1;
        end else begin
            reset_release_meta <= 1'b0;
            controller_reset <= reset_release_meta;
        end
    end

    fes_sdram #(
        .CLK_PS(CLK_PS), .CAS(CAS), .BURST(BURST), .OPEN_ROW(OPEN_ROW), .BANK_LOW(BANK_LOW),
        .DQM_ON_ADDR(0), .ROW_W(13), .COL_W(10), .BANK_W(2), .CS_COUNT(2), .CS_BROADCAST(1),
        .PHY_READ_EXTRA(PHY_READ_EXTRA), .T_RCD_PS(T_RCD_PS), .T_RP_PS(T_RP_PS), .T_RAS_PS(T_RAS_PS),
        .T_RC_PS(T_RC_PS), .T_RRD_PS(T_RRD_PS), .T_WR_PS(T_WR_PS), .T_RFC_PS(T_RFC_PS),
        .T_MRD_PS(T_MRD_PS), .T_MRD_CK(T_MRD_CK), .T_REFI_PS(T_REFI_PS), .T_INIT_PS(T_INIT_PS),
        .INIT_CKE_LOW(0), .EMRS(1), .EMRS_BA(2'b10), .EMRS_VALUE(13'd0),
        .REFRESH_POSTPONE(REFRESH_POSTPONE)
    ) controller (
        .clk(clk), .reset(controller_reset), .ready(ready),
        .req_valid(req_valid), .req_ready(req_ready), .req_write(req_write),
        .req_addr(req_addr), .req_wdata(req_wdata), .req_be(req_be),
        .rd_valid(rd_valid), .rd_data(rd_data), .wr_ack(wr_ack),
        .stop(stop), .busy(busy),
        .sd_cke(dram_cke), .sd_cs_n(dram_cs_n), .sd_ras_n(dram_ras_n), .sd_cas_n(dram_cas_n),
        .sd_we_n(dram_we_n), .sd_ba(dram_ba), .sd_a(dram_addr), .sd_dqm(dram_dqm),
        .sd_dq_out(dq_o), .sd_dq_oe(dq_oe), .sd_dq_in(dq_sample)
    );

    assign dram_clk = ~clk;
    always @(negedge clk)
        dq_sample <= dq_i;
endmodule
