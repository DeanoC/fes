// Replay-only monitor. Count a position once, when the walker advances.
// The AABB estimate tests pixel centers against the original vertex extrema.
module frame_walk_profile (
    input logic clk, start, done, clear_tile, visibility, resolve, advance, covered, winner,
    input logic [4:0] x, y,
    input logic signed [2:0][25:0] vx, vy
);
    int tested[3], inside_box[3], fragments[3], shaded[3];
    int resolve_tiles;
    logic saw_resolve;
    wire [1:0] phase = visibility ? 0 : resolve ? 1 : 2;
    wire signed [25:0] px = $signed({7'b0, x, 1'b1, 13'b0});
    wire signed [25:0] py = $signed({7'b0, y, 1'b1, 13'b0});
    always @(posedge clk) begin
        if (start) begin
            resolve_tiles <= 0;
            saw_resolve <= 0;
            tested <= '{default:0};
            inside_box <= '{default:0};
            fragments <= '{default:0};
            shaded <= '{default:0};
        end else if (clear_tile) begin
            saw_resolve <= 0;
        end else if (advance) begin
            if (resolve && !saw_resolve) begin
                resolve_tiles <= resolve_tiles + 1;
                saw_resolve <= 1;
            end
            tested[phase] <= tested[phase] + 1;
            if (!(px < $signed(vx[0]) && px < $signed(vx[1]) && px < $signed(vx[2])) &&
                !(px > $signed(vx[0]) && px > $signed(vx[1]) && px > $signed(vx[2])) &&
                !(py < $signed(vy[0]) && py < $signed(vy[1]) && py < $signed(vy[2])) &&
                !(py > $signed(vy[0]) && py > $signed(vy[1]) && py > $signed(vy[2])))
                inside_box[phase] <= inside_box[phase] + 1;
            if (covered) fragments[phase] <= fragments[phase] + 1;
            if (covered && !visibility && (!resolve || winner)) shaded[phase] <= shaded[phase] + 1;
        end
    end

    always @(posedge done) begin
        $display("tiles with opaque resolve work=%0d", resolve_tiles);
        for (int i = 0; i < 3; i++)
            $display("walk phase=%0d tested=%0d bbox=%0d covered=%0d shaded=%0d",
                     i, tested[i], inside_box[i], fragments[i], shaded[i]);
    end
endmodule

bind fes_holly_frame frame_walk_profile profile (
    .clk, .start, .done(frame_done), .clear_tile(clear_tile), .visibility(raster.visibility_pass), .resolve(raster.resolve_pass),
    .advance(raster.triangle.advance), .covered(raster.fragment_valid), .winner(raster.winner),
    .x(raster.fragment_x), .y(raster.fragment_y), .vx(raster.triangle.vx), .vy(raster.triangle.vy)
);
