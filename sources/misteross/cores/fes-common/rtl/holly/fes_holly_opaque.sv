// Tile commands and one opaque triangle at a time.
module fes_holly_opaque (
    input  logic clk, reset,
    input  logic cmd_valid,
    output logic cmd_ready,
    input  logic [1:0] cmd_op,
    input  logic [4:0] cmd_x, cmd_y,
    input  logic [15:0] cmd_color,
    input  logic [23:0] clear_depth,
    input  logic cmd_depth_equal,
    input  logic signed [2:0][15:0] tri_x, tri_y,
    input  logic [2:0][23:0] tri_depth,
    output logic pixel_valid,
    input  logic pixel_ready,
    output logic [15:0] pixel_color,
    output logic [23:0] pixel_depth
);
    localparam logic [1:0] TRIANGLE = 1;
    logic draw, tri_ready, fragment_valid, tile_ready, tile_valid, submit_triangle;
    logic [4:0] fragment_x, fragment_y;
    logic [23:0] fragment_depth;
    logic [15:0] triangle_color;
    logic triangle_depth_equal;

    assign draw = !tri_ready && !reset;
    assign cmd_ready = !draw && tile_ready;
    assign submit_triangle = cmd_valid && cmd_ready && cmd_op == TRIANGLE;
    assign tile_valid = draw ? fragment_valid : cmd_valid && cmd_op != TRIANGLE;

    always_ff @(posedge clk)
        if (submit_triangle) begin
            triangle_color <= cmd_color;
            triangle_depth_equal <= cmd_depth_equal;
        end

    fes_holly_triangle triangle (
        .clk, .reset, .tri_valid(submit_triangle), .tri_ready, .tri_x, .tri_y, .tri_depth,
        .fragment_valid, .fragment_ready(tile_ready),
        .fragment_x, .fragment_y, .fragment_depth
    );

    fes_holly_tile tile_buffer (
        .clk, .reset, .cmd_valid(tile_valid), .cmd_ready(tile_ready),
        .cmd_op(draw ? TRIANGLE : cmd_op),
        .cmd_x(draw ? fragment_x : cmd_x), .cmd_y(draw ? fragment_y : cmd_y),
        .cmd_color(draw ? triangle_color : cmd_color),
        .cmd_depth_equal(draw && triangle_depth_equal),
        .cmd_depth(draw ? fragment_depth : clear_depth), .cmd_dx(24'sd0), .cmd_dy(24'sd0),
        .pixel_valid, .pixel_ready, .pixel_color, .pixel_depth
    );
endmodule
