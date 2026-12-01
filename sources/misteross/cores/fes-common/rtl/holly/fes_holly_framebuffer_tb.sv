module fes_holly_framebuffer_tb;
    logic clk = 0;
    always #2.5ns clk <= !clk;

    logic reset = 1, reg_valid = 0, frame_begin = 0, frame_end = 0;
    logic [6:0] reg_word;
    logic [25:0] reg_data;
    logic frame_done, pixel_ready, write_valid, unused_row_end;
    logic pixel_valid = 0, write_ready = 0;
    logic [9:0] pixel_x;
    logic [8:0] pixel_y;
    logic [15:0] pixel_color;
    logic [28:0] write_address;
    logic [3:0] write_mask;
    logic [31:0] write_data;

    fes_holly_framebuffer dut (.write_row_end(unused_row_end), .*);

    task automatic config_write(logic [6:0] word_index, logic [25:0] value);
        reg_valid = 1;
        reg_word = word_index;
        reg_data = value;
        @(negedge clk);
        reg_valid = 0;
    endtask

    task automatic begin_frame;
        config_write(7'h05, 0);
        frame_begin = 1;
        @(negedge clk);
        frame_begin = 0;
    endtask

    task automatic pixel(logic [9:0] x, logic [15:0] color);
        assert (pixel_ready);
        pixel_x = x;
        pixel_y = 10;
        pixel_color = color;
        pixel_valid = 1;
        @(negedge clk);
        pixel_valid = 0;
    endtask

    task automatic expect_write(logic [28:0] addr, logic [3:0] mask, logic [15:0] color);
        wait (write_valid);
        @(negedge clk);
        assert (write_address == addr && write_mask == mask && write_data == {color, color});
        write_ready = 1;
        @(negedge clk);
        write_ready = 0;
    endtask

    initial begin
        #1000ns;
        $fatal(1, "Framebuffer test timed out");
    end

    initial begin
        repeat (2) @(negedge clk);
        reset = 0;
        config_write(7'h13, 160);
        config_write(7'h18, 26'h200000);
        config_write(7'h1a, 26'h210020);
        config_write(7'h1b, 26'h0a000a);
        begin_frame();
        config_write(7'h18, 26'h300000); // The live frame keeps its snapshot.

        pixel(31, 16'hffff);
        assert (pixel_ready && !write_valid);
        pixel(32, 16'h1234);
        expect_write(29'h05203240, 4'b0011, 16'h1234);
        pixel(33, 16'habcd);
        frame_end = 1;
        @(negedge clk);
        frame_end = 0;
        wait (write_valid);
        repeat (4) begin
            @(negedge clk);
            assert (!frame_done && !pixel_ready && write_valid);
            assert ({write_address, write_mask, write_data} == {29'h05203240, 4'b1100, 32'habcdabcd});
        end
        write_ready = 1;
        @(negedge clk);
        assert (!frame_done);
        write_ready = 0;
        @(negedge clk);
        assert (frame_done && pixel_ready && !write_valid);

        begin_frame();
        pixel(32, 16'h5678);
        expect_write(29'h05303240, 4'b0011, 16'h5678);
        $display("Holly framebuffer clip, stride, lanes, snapshot and write drain passed");
        $finish;
    end
endmodule
