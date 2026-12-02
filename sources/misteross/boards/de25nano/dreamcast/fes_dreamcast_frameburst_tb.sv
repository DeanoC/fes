// Exercise the board adapter directly, independently backpressuring AW, W and B.
module fes_dreamcast_frameburst_tb;
    bit clk, reset, valid, fb, writing = 1, loader_valid;
    always #5 clk <= !clk;
    logic [31:0][15:0] pixels;
    logic [4:0] last_lane;
    logic [28:0] address;
    wire [3:0] mask = 0;
    wire [31:0] data = 0;
    logic [31:0] read_data;
    logic [255:0] read_line;
    localparam logic [255:0] READ_BEAT = {32'd7,32'd6,32'd5,32'd4,32'd3,32'd2,32'd1,32'hcafe1234};
    logic ready, fault, awvalid, wvalid, wlast, bready, arvalid, rready;
    logic [24:0] awaddr, araddr;
    logic [7:0] awlen;
    logic [255:0] wdata;
    logic [31:0] wstrb;
    bit awready, wready, bvalid, rvalid;
    logic loader_started, loader_ready, idle;
    logic unused_sys_ready, unused_sys_rvalid;
    logic [31:0] unused_sys_data;
    fes_dreamcast_vram_axi dut (
        .clk, .reset, .memory_ready(1'b1), .valid, .write(writing),
        .framebuffer_write(fb), .framebuffer_pixels(pixels), .framebuffer_last_lane(last_lane), .address, .mask,
        .wdata(data), .ready, .fault, .rdata(read_data), .read_line,
        .sys_valid(1'b0), .sys_ram(1'b0), .sys_flash(1'b0), .sys_address('0),
        .sys_mask('0), .sys_wdata('0), .sys_ready(unused_sys_ready),
        .sys_rvalid(unused_sys_rvalid), .sys_rdata(unused_sys_data),
        .loader_valid, .loader_write(1'b0), .loader_word('0), .loader_mask('0),
        .loader_wdata('0), .loader_started, .loader_ready, .idle,
        .axi_awaddr(awaddr), .axi_awlen(awlen), .axi_araddr(araddr), .axi_awvalid(awvalid),
        .axi_arvalid(arvalid), .axi_wvalid(wvalid), .axi_wlast(wlast), .axi_awready(awready),
        .axi_arready(1'b1), .axi_wready(wready), .axi_wdata(wdata), .axi_wstrb(wstrb),
        .axi_bvalid(bvalid), .axi_rvalid(rvalid), .axi_rlast(1'b1), .axi_bresp('0),
        .axi_rresp('0), .axi_rdata(READ_BEAT), .axi_bready(bready), .axi_rready(rready)
    );

    task automatic row(input bit bank, input int first, last);
        address = 29'h05000000 + (bank ? 29'h400000 : 0) + 29'(first*2);
        last_lane = 5'(last);
        for (int x=first; x<=last; x++) pixels[x%32] = 16'hd000 + 16'(x);
        valid = 1;
        fb = 1;
        do @(posedge clk); while (!ready);
        @(negedge clk);
        valid = 0;
    endtask

    task automatic burst(input bit bank, input int first, last, input bit data_first);
        int lo, hi;
        lo = first / 8;
        hi = last / 8;
        wait (awvalid && wvalid);
        assert (awaddr == 25'(32*lo) && awlen == 8'(hi-lo));
        if (!data_first) begin
            @(negedge clk); awready = 1;
            @(negedge clk); awready = 0;
        end
        for (int beat=lo; beat<=hi; beat++) begin
            logic [31:0] expected;
            expected = 0;
            for (int i=0; i<8; i++) begin
                int x, lane;
                x = beat*8+i;
                lane = (i/2)*8 + (bank ? 4 : 0) + (i%2)*2;
                if (x >= first && x <= last) begin
                    expected[lane+:2] = 2'b11;
                    assert (wdata[lane*8+:16] == 16'hd000 + 16'(x));
                end
            end
            repeat (2) @(posedge clk);
            assert (wvalid && wstrb == expected && wlast == (beat == hi));
            @(negedge clk); wready = 1;
            @(negedge clk); wready = 0;
        end
        if (data_first) begin
            assert (awvalid && awaddr == 25'(32*lo) && awlen == 8'(hi-lo));
            awready = 1;
            @(negedge clk); awready = 0;
        end
        repeat (3) begin
            @(posedge clk);
            assert (!ready && !loader_started && !loader_ready && !arvalid);
        end
        @(negedge clk); bvalid = 1;
        @(posedge clk); assert (bready);
        @(negedge clk); bvalid = 0;
    endtask

    initial begin
        reset = 1;
        repeat (2) @(negedge clk);
        reset = 0;
        // Full row, then an unaligned clipped row crossing a 128-byte AXI group.
        fork
            begin
                row(0,0,31);
                row(1,29,38);
                // Request the loader while the single-pixel row is already in flight.
                fork
                    row(0,2,2);
                    begin
                        wait (awvalid);
                        @(negedge clk);
                        loader_valid = 1;
                    end
                join
                do @(posedge clk); while (!loader_started);
                do @(posedge clk); while (!arvalid);
                assert (araddr == 0);
                @(negedge clk); rvalid = 1;
                @(posedge clk); assert (rready);
                @(negedge clk); rvalid = 0;
                wait (loader_ready);
                assert (read_line == READ_BEAT);
                assert (read_data == 32'hcafe1234 && !fault);
                @(negedge clk); loader_valid = 0;
            end
            begin
                burst(0,0,31,1);
                burst(1,29,31,0);
                burst(1,32,38,1);
                burst(0,2,2,0);
            end
        join
        @(negedge clk); assert (idle);
        $display("PASS framebuffer AXI tile bursts, clipped strobes, alias fence and independent channels");
        $finish;
    end
    initial #100000 $fatal(1,"framebuffer burst timeout");
endmodule
