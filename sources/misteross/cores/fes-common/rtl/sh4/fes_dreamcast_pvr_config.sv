// PVR identification and texture-memory control. The memory backend
// consumes the three retained SDRAM configuration words.
module fes_dreamcast_pvr_config (
    input  logic        clk, reset,
    input  logic        reg_valid,
    input  logic [28:2] reg_address,
    input  logic [3:0]  reg_wstrb,
    input  logic [31:0] reg_wdata,
    output logic        reg_selected, reg_rvalid,
    output logic [31:0] reg_rdata,
    output logic [31:0] sdram_config, sdram_refresh, sdram_arb_config
);
    localparam logic [28:2] ID = 27'h017e000, REVISION = 27'h017e001,
                            SDRAM_REFRESH = 27'h017e028, SDRAM_ARB_CFG = 27'h017e029,
                            SDRAM_CFG = 27'h017e02a;
    logic write_pending;
    logic [5:0] write_slot;
    logic [31:0] write_data;

    assign reg_selected = reg_address inside {ID, REVISION, SDRAM_REFRESH, SDRAM_ARB_CFG, SDRAM_CFG};

    always_ff @(posedge clk) begin
        reg_rvalid <= !reset && reg_valid && reg_selected && reg_wstrb == 0;
        case (reg_address[7:2])
            ID[7:2]: reg_rdata <= 32'h17fd_11db;
            REVISION[7:2]: reg_rdata <= 32'h0000_0011;
            SDRAM_REFRESH[7:2]: reg_rdata <= sdram_refresh;
            SDRAM_ARB_CFG[7:2]: reg_rdata <= sdram_arb_config;
            SDRAM_CFG[7:2]: reg_rdata <= sdram_config;
            default: reg_rdata <= 0;
        endcase

        write_pending <= !reset && reg_valid && reg_selected && reg_wstrb == 4'hf;
        if (reg_valid && reg_wstrb == 4'hf) begin
            write_slot <= reg_address[7:2];
            write_data <= reg_wdata;
        end
        if (reset) begin
            sdram_refresh <= 32'h0000_0020;
            sdram_arb_config <= 32'h0000_001f;
            sdram_config <= 32'h15f2_8997;
        end else if (write_pending) case (write_slot)
            SDRAM_REFRESH[7:2]: sdram_refresh <= write_data;
            SDRAM_ARB_CFG[7:2]: sdram_arb_config <= write_data;
            SDRAM_CFG[7:2]: sdram_config <= write_data;
            default: ;
        endcase
    end
endmodule
