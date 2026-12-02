// Exercise entries which share a RAM-resident validity mask.
module fes_holly_texture_cache_tb;
    logic clk = 0, reset = 1, invalidate_all = 0, write_valid = 0;
    logic [22:2] write_word = 0;
    logic request_valid = 0, request_ready, response_valid, read_valid, read_ready = 0;
    logic [22:1] request_address = 0;
    logic [15:0] response_data;
    logic [28:0] read_address;
    logic [31:0] read_data = 0;
    always #5ns clk <= !clk;
    fes_holly_texture_cache dut (.*);

    task automatic fetch(input logic [22:2] word_addr, input logic [15:0] color,
                         input bit expect_miss, input bit snoop_on_fill = 0);
        while (!request_ready) @(negedge clk);
        request_valid = 1;
        request_address = {word_addr, 1'b0};
        @(negedge clk);
        request_valid = 0;
        while (!response_valid && !read_valid) @(negedge clk);
        assert (read_valid == expect_miss);
        if (read_valid) begin
            assert (read_address == {6'h08, word_addr, 2'b0});
            read_data = {16'b0, color};
            read_ready = 1;
            write_valid = snoop_on_fill;
            write_word = 0;
            @(negedge clk);
            read_ready = 0;
            write_valid = 0;
            while (!response_valid) @(negedge clk);
        end
        assert (response_data == color);
        @(negedge clk);
    endtask

    initial begin
        #10000ns;
        $fatal(1, "Cache response timeout");
    end
    initial begin
        repeat (2) @(negedge clk);
        reset = 0;
        // Word addresses 0, 0x108 and 0x210 fold to indices 0, 0x100 and 0x200.
        fetch(0, 'h1234, 1);
        fetch('h108, 'h5678, 1);
        fetch(1, 'h1111, 1);
        fetch(0, 'h1234, 0);
        fetch('h108, 'h5678, 0);
        // A concurrent write to word zero discards the old mask as 0x210 fills.
        fetch('h210, 'h3333, 1, 1);
        fetch('h210, 'h3333, 0);
        fetch(1, 'h1111, 0);
        fetch('h108, 'haaaa, 1);
        fetch(0, 'hbbbb, 1);
        invalidate_all = 1;
        @(negedge clk);
        invalidate_all = 0;
        fetch('h108, 'hcccc, 1);
        fetch(0, 'hdddd, 1);
        fetch('h210, 'heeee, 1);
        fetch(1, 'hffff, 1);
        $display("Texture cache group refill, concurrent snoop and global flush PASS");
        $finish;
    end
endmodule
