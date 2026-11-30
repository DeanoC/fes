// The board JTAG master can stage BIOS and flash while the SH-4 is held in reset.
// After launch the host can read the guest's work RAM and VRAM.
module fes_dreamcast_loader (
    input  logic clk, reset, memory_reset, memory_ready, memory_fault, memory_idle,
    input  logic [31:0] host_address, host_writedata,
    input  logic [3:0] host_byteenable,
    input  logic host_read, host_write,
    input  logic [31:0] fb_control, fb_size,
    input  logic [23:0] fb_address,
    input  logic fb_field,
    output logic host_waitrequest, host_readdatavalid,
    output logic [31:0] host_readdata,
    output logic running,
    output logic memory_valid, memory_write,
    output logic [24:2] memory_word,
    output logic [3:0] memory_mask,
    output logic [31:0] memory_wdata,
    input  logic memory_started, memory_done,
    input  logic [31:0] memory_rdata
);
    localparam logic [31:0] ID = 32'h44434c31, START = 32'h52554e21;
    logic firmware, work_ram, video_ram, memory_access, host_request, launch;
    logic [31:0] sampled_fb_size;
    logic [24:0] sampled_fb_address;
    typedef enum logic [1:0] {IDLE, TRANSFER, DRAIN} transfer_t;
    transfer_t transfer;

    assign firmware = host_address >= 32'h0080_0000 && host_address < 32'h00a2_0000;
    assign work_ram = host_address >= 32'h0100_0000 && host_address < 32'h0200_0000;
    assign video_ram = host_address[31:23] == 9'h004;
    assign host_request = host_read || host_write;
    assign memory_access = host_address[1:0] == 0 &&
                           ((host_read && (firmware || work_ram || (running && video_ram))) ||
                            (host_write && !running && (firmware || host_address == 32'h0104_0000)));
    assign launch = host_write && host_address == 8 && host_byteenable == 4'hf &&
                    host_writedata == START;
    assign memory_valid = !reset && !memory_reset && memory_ready && transfer == IDLE && memory_access;
    assign memory_write = host_write;
    // Expose the linear framebuffer view of VRAM. LPDDR4 interleaves the
    // two Dreamcast banks in four-byte units.
    assign memory_word = video_ram ? {2'b0, host_address[21:2], host_address[22]} : host_address[24:2];
    assign memory_mask = host_byteenable;
    assign memory_wdata = host_writedata;
    assign host_waitrequest = reset ||
                              (transfer != IDLE && !(transfer == TRANSFER && memory_done && memory_ready)) ||
                              (transfer == IDLE && (memory_access || (launch && memory_ready && !memory_idle)));

    // The adapter owns the AXI request after granting it. A reset Avalon
    // master can withdraw its request while AXI is still returning a reply.
    // Drain that reply before accepting another Avalon request. Only the
    // reset of the AXI controller itself can discard an unfinished AXI beat.
    always_ff @(posedge clk) begin
        if (reset || memory_reset) begin
            transfer <= IDLE;
        end else begin
            case (transfer)
                IDLE: if (memory_started)
                    transfer <= TRANSFER;
                TRANSFER: if (memory_done)
                    transfer <= IDLE;
                else if (!host_request || !memory_ready)
                    transfer <= DRAIN;
                DRAIN: if (memory_done)
                    transfer <= IDLE;
                default: transfer <= IDLE;
            endcase
        end
    end

    always_ff @(posedge clk) begin
        if (reset) begin
            running <= 0;
            host_readdatavalid <= 0;
            host_readdata <= 0;
            sampled_fb_size <= 0;
            sampled_fb_address <= 0;
        end else begin
            if (memory_reset || !memory_ready)
                running <= 0;
            else if (launch && !host_waitrequest && !memory_fault)
                running <= 1;

            host_readdatavalid <= host_read && !host_waitrequest;
            if (host_read && !host_waitrequest) begin
                case (host_address)
                    0: host_readdata <= ID;
                    4: host_readdata <= {29'b0, memory_fault, running, memory_ready};
                    // The first word takes a coherent sample of the active field.
                    12: begin
                        host_readdata <= fb_control;
                        sampled_fb_size <= fb_size;
                        sampled_fb_address <= {fb_field, fb_address};
                    end
                    16: host_readdata <= sampled_fb_size;
                    20: host_readdata <= {7'b0, sampled_fb_address};
                    default: host_readdata <= transfer == TRANSFER && !memory_fault ? memory_rdata : '1;
                endcase
            end
        end
    end
endmodule
