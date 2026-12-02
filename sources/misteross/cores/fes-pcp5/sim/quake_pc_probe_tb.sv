module frame_probe_tb;
    bit clk, reset, game;
    logic [31:0] eip=0, u=0, v=0, edx=0;
    logic [1:0] n=0;
    logic [4:0] count=0;
    logic [127:0] bytes=0;
    quake_pc_probe probe(.clk,.reset,.paged_game(game),.stopped(1'b0),.cs(16'ha4),
                         .linear_pc(32'h10000000+eip),.cr0(32'h80000011),.cr3(32'h36000),.cr4(32'h10),
                         .eip,.retired_u(u),.retired_v(v),.host_frame(edx),.retired(n),.bytes,.count);
    task automatic tick;
        #1 clk=1; #1 clk=0;
    endtask
    task automatic set_fetch(input logic [31:0] pc, input logic [127:0] insns, input logic [4:0] valid_bytes);
        n=0; eip=pc; bytes=insns; count=valid_bytes; tick();
    endtask
    task automatic retire(input logic [31:0] pc, input logic [31:0] first, second, input logic [1:0] number);
        eip=pc; u=first; v=second; n=number; bytes=0; count=0; tick();
    endtask
    initial begin
        reset=1;tick();reset=0;game=1;
        set_fetch(32'h3aad,128'h0006c98c1589,5); retire(32'h3ab3,32'h3aad,0,1);
        set_fetch(32'h3aad,128'h0006c98c158a,6); retire(32'h3ab3,32'h3aad,0,1);
        game=0;set_fetch(32'h3aad,128'h0006c98c1589,6); game=1;
        retire(32'h3ab3,32'h3aad,0,1);
        set_fetch(32'h3aad,128'h0006c98c1589,6); retire(32'h3ab3,32'h0100,0,1);
        set_fetch(32'h3aad,128'h0006c98c1589,6); set_fetch(32'h3aad,0,0);
        edx=44;retire(32'h3ab3,32'h3aad,0,1);
        set_fetch(32'h3ba0,128'h00000001b89090,7);
        edx=45;retire(32'h3ba7,32'h3ba0,32'h3ba2,2);
        set_fetch(32'h3aad,128'h0006c98c1589,6);reset=1;tick();reset=0;
        retire(32'h3ab3,32'h3aad,0,1);
        $finish;
    end
endmodule
