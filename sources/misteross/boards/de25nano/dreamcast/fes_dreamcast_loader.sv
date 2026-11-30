// The board JTAG master can stage BIOS and flash while the SH-4 is held in reset.
// Once started it can only read LPDDR4, including the guest's work-RAM result.
module fes_dreamcast_loader (
    input  logic clk, reset, memory_ready, memory_fault,
    input  logic [31:0] host_address, host_writedata,
    input  logic [3:0] host_byteenable,
    input  logic host_read, host_write,
    output logic host_waitrequest, host_readdatavalid,
    output logic [31:0] host_readdata,
    output logic running,
    output logic memory_valid, memory_write,
    output logic [24:2] memory_word,
    output logic [3:0] memory_mask,
    output logic [31:0] memory_wdata,
    input  logic memory_done,
    input  logic [31:0] memory_rdata
);
    localparam logic [31:0] ID = 32'h44434c31, START = 32'h52554e21;
    logic firmware, work_ram;

    assign firmware = host_address >= 32'h0080_0000 && host_address < 32'h00a2_0000;
    assign work_ram = host_address >= 32'h0100_0000 && host_address < 32'h0200_0000;
    assign memory_valid = !reset && memory_ready && host_address[1:0] == 0 &&
                          ((host_read && (firmware || work_ram)) ||
                           (host_write && !running && (firmware || host_address == 32'h0104_0000)));
    assign memory_write = host_write;
    assign memory_word = host_address[24:2];
    assign memory_mask = host_byteenable;
    assign memory_wdata = host_writedata;
    assign host_waitrequest = memory_valid && !memory_done;

    always_ff @(posedge clk) begin
        if (reset) begin
            running <= 0;
            host_readdatavalid <= 0;
            host_readdata <= 0;
        end else begin
            if (!memory_ready)
                running <= 0;
            else if (host_write && host_address == 8 && host_byteenable == 4'hf &&
                     host_writedata == START && !memory_fault)
                running <= 1;

            host_readdatavalid <= host_read && !host_waitrequest;
            if (host_read && !host_waitrequest) begin
                case (host_address)
                    0: host_readdata <= ID;
                    4: host_readdata <= {29'b0, memory_fault, running, memory_ready};
                    default: host_readdata <= memory_valid && !memory_fault ? memory_rdata : '1;
                endcase
            end
        end
    end
endmodule
