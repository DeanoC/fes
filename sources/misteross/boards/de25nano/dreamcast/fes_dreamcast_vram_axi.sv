// Dreamcast VRAM in the first 8 MiB of the FPGA LPDDR4 bank. Every AXI
// transaction transfers one aligned 256-bit beat, with byte strobes for writes.
module fes_dreamcast_vram_axi (
    input  logic clk, reset, memory_ready,
    input  logic valid, write,
    input  logic [28:0] address,
    input  logic [3:0] mask,
    input  logic [31:0] wdata,
    output logic ready, fault,
    output logic [31:0] rdata,
    output logic [22:0] axi_awaddr, axi_araddr,
    output logic axi_awvalid, axi_arvalid, axi_wvalid,
    input  logic axi_awready, axi_arready, axi_wready,
    output logic [255:0] axi_wdata,
    output logic [31:0] axi_wstrb,
    input  logic axi_bvalid, axi_rvalid, axi_rlast,
    input  logic [1:0] axi_bresp, axi_rresp,
    input  logic [255:0] axi_rdata,
    output logic axi_bready, axi_rready
);
    typedef enum logic [2:0] {IDLE, WRITE_BEAT, WRITE_REPLY, READ_ADDR, READ_REPLY, READ_WORD, DONE} state_t;
    state_t state;
    logic [22:2] word_address, captured_address;
    logic aw_pending, w_pending;
    logic [255:0] read_line;

    // The linear aperture places the two 4 MiB banks end to end.
    // In the interleaved aperture each bank contributes a four-byte word.
    assign word_address = address[24] ? {address[21:2], address[22]} : address[22:2];
    assign axi_awaddr = {captured_address[22:5], 5'b0};
    assign axi_araddr = axi_awaddr;
    assign axi_awvalid = !reset && state == WRITE_BEAT && aw_pending;
    assign axi_wvalid = !reset && state == WRITE_BEAT && w_pending;
    assign axi_bready = !reset && state == WRITE_REPLY;
    assign axi_arvalid = !reset && state == READ_ADDR;
    assign axi_rready = !reset && state == READ_REPLY;
    assign ready = !reset && state == DONE;

    always_ff @(posedge clk) begin
        if (reset) begin
            state <= IDLE;
            fault <= 0;
        end else begin
            case (state)
                IDLE: if (valid && memory_ready) begin
                    if (address[23] || !(address[28:24] inside {5'h04, 5'h05}) || address[1:0] != 0) begin
                        rdata <= '1;
                        state <= DONE;
                    end else begin
                        captured_address <= word_address;
                        if (write) begin
                            axi_wdata <= {8{wdata}};
                            axi_wstrb <= {28'b0, mask} << {word_address[4:2], 2'b0};
                            aw_pending <= 1;
                            w_pending <= 1;
                            state <= WRITE_BEAT;
                        end else begin
                            state <= READ_ADDR;
                        end
                    end
                end
                WRITE_BEAT: begin
                    if (axi_awready)
                        aw_pending <= 0;
                    if (axi_wready)
                        w_pending <= 0;
                    if ((!aw_pending || axi_awready) && (!w_pending || axi_wready))
                        state <= WRITE_REPLY;
                end
                WRITE_REPLY: if (axi_bvalid) begin
                    fault <= fault || axi_bresp != 0;
                    state <= DONE;
                end
                READ_ADDR: if (axi_arready)
                    state <= READ_REPLY;
                READ_REPLY: if (axi_rvalid) begin
                    if (axi_rresp != 0 || !axi_rlast) begin
                        fault <= 1;
                        read_line <= '1;
                    end else begin
                        read_line <= axi_rdata;
                    end
                    if (axi_rlast)
                        state <= READ_WORD;
                end
                READ_WORD: begin
                    rdata <= read_line[{captured_address[4:2], 5'b0}+:32];
                    state <= DONE;
                end
                DONE: state <= IDLE;
                default: state <= IDLE;
            endcase
        end
    end
endmodule
