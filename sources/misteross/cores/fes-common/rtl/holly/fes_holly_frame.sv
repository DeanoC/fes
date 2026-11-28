// Tile frame renderer. Store complete TA triangles, then visit each tile
// and stream its RGB565 pixels with explicit screen-space coordinates.
module fes_holly_frame #(
    parameter int TILES_X = 20,
    parameter int TILES_Y = 15
) (
    input  logic clk, reset, list_init, start,
    input  logic ta_valid, ta_last,
    output logic ta_ready,
    input  logic [31:0] ta_data,
    output logic [4:0] list_done,
    output logic parameter_progress,
    output logic [31:0] parameter_bytes,
    output logic [9:0] primitive_count,
    output logic frame_begin, frame_valid, frame_done, fault,
    input  logic frame_ready, texture_half_offset,
    output logic texture_valid,
    input  logic texture_ready,
    output logic [28:0] texture_address,
    input  logic [31:0] texture_data,
    output logic [9:0] frame_x,
    output logic [8:0] frame_y,
    output logic [15:0] frame_color
);
    typedef enum logic [3:0] {
        COLLECT, CLEAR_TILE, FETCH_TRIANGLE, POSITION, BOUNDS, ISSUE,
        READ_PIXEL, OUTPUT_PIXEL
    } state_t;
    state_t state;
    logic start_pending, init_pending, reset_lists, frame_fault, ta_fault;
    logic ta_idle, decoder_ready, decoder_valid, triangle_valid, triangle_ready;
    logic [184:0] triangle, stored;
    logic [63:0] material, stored_material;
    logic signed [2:0][17:0] triangle_u, triangle_v, stored_u, stored_v;
    (* ramstyle = "M20K, no_rw_check" *) logic [356:0] scene [512];
    logic [9:0] cursor;
    logic [4:0] tile_x, pixel_x, pixel_y;
    logic [3:0] tile_y;
    logic [2:0] x_below, x_above, y_below, y_above, in_range;
    logic outside_tile;
    logic signed [2:0][17:0] local_x, local_y;
    logic signed [2:0][15:0] local_x16, local_y16;
    logic tile_cmd_valid, tile_cmd_ready, tile_pixel_valid, tile_pixel_ready;
    logic [1:0] tile_cmd;
    logic [23:0] unused_pixel_depth;

    assign reset_lists = state == COLLECT && (list_init || init_pending);
    assign decoder_valid = ta_valid && state == COLLECT && !reset_lists &&
                           !(start_pending && ta_idle);
    assign ta_ready = decoder_ready && state == COLLECT && !reset_lists &&
                      !(start_pending && ta_idle);
    assign triangle_ready = state == COLLECT && !reset_lists;
    assign fault = ta_fault || frame_fault;
    assign frame_begin = !reset && state == COLLECT && start_pending && ta_idle && !reset_lists;

    fes_holly_ta decoder (
        .clk, .reset(reset || reset_lists), .valid(decoder_valid), .last(ta_last),
        .ready(decoder_ready), .idle(ta_idle), .data(ta_data),
        .triangle_valid, .triangle_ready, .triangle, .material, .triangle_u, .triangle_v, .list_done,
        .fault(ta_fault), .parameter_progress, .parameter_bytes
    );

    always_ff @(posedge clk) begin
        if (triangle_valid && triangle_ready && !primitive_count[9])
            scene[primitive_count[8:0]] <= {material, triangle_u, triangle_v, triangle};
        if (state == FETCH_TRIANGLE)
            {stored_material, stored_u, stored_v, stored} <= scene[cursor[8:0]];
    end

    for (genvar i = 0; i < 3; ++i) begin : vertex
        always_ff @(posedge clk) if (state == POSITION) begin
            local_x[i] <= 18'($signed(stored[16*i+:16])) - $signed({4'b0, tile_x, 9'b0});
            local_y[i] <= 18'($signed(stored[48+16*i+:16])) - $signed({5'b0, tile_y, 9'b0});
        end
        assign local_x16[i] = local_x[i][15:0];
        assign local_y16[i] = local_y[i][15:0];
        assign x_below[i] = $signed(local_x[i]) < 18'sd8;
        assign x_above[i] = $signed(local_x[i]) > 18'sd504;
        assign y_below[i] = $signed(local_y[i]) < 18'sd8;
        assign y_above[i] = $signed(local_y[i]) > 18'sd504;
        assign in_range[i] = local_x[i][17:15] inside {3'b000, 3'b111} &&
                             local_y[i][17:15] inside {3'b000, 3'b111};
    end
    assign outside_tile = (&x_below) || (&x_above) || (&y_below) || (&y_above);

    assign tile_cmd_valid = !reset && (state inside {CLEAR_TILE, ISSUE, READ_PIXEL});
    assign tile_cmd = state == ISSUE ? 2'd1 : state == READ_PIXEL ? 2'd2 : 2'd0;
    assign frame_x = {tile_x, pixel_x};
    assign frame_y = {tile_y, pixel_y};
    assign frame_valid = state == OUTPUT_PIXEL && tile_pixel_valid;
    assign tile_pixel_ready = state == OUTPUT_PIXEL && frame_ready;

    fes_holly_opaque #(.TEXTURES(1)) raster (
        .clk, .reset, .cmd_valid(tile_cmd_valid), .cmd_ready(tile_cmd_ready), .cmd_op(tile_cmd),
        .cmd_x(pixel_x), .cmd_y(pixel_y), .cmd_color(state == ISSUE ? stored[183:168] : 16'd0),
        .clear_depth(24'd0), .cmd_depth_equal(stored[184]),
        .tri_x(local_x16), .tri_y(local_y16), .tri_depth(stored[167:96]),
        .tri_u(stored_u), .tri_v(stored_v), .material(stored_material),
        .texture_half_offset, .texture_valid, .texture_ready, .texture_address, .texture_data,
        .pixel_valid(tile_pixel_valid), .pixel_ready(tile_pixel_ready),
        .pixel_color(frame_color), .pixel_depth(unused_pixel_depth)
    );

    always_ff @(posedge clk) begin
        frame_done <= 0;
        if (reset) begin
            state <= COLLECT;
            start_pending <= 0;
            init_pending <= 0;
            primitive_count <= 0;
            frame_fault <= 0;
        end else begin
            if (start)
                start_pending <= 1;
            if (list_init && state != COLLECT)
                init_pending <= 1;
            if (reset_lists) begin
                init_pending <= 0;
                primitive_count <= 0;
                frame_fault <= 0;
            end else if (triangle_valid && triangle_ready) begin
                if (!primitive_count[9])
                    primitive_count <= primitive_count + 1'b1;
                else
                    frame_fault <= 1;
            end

            case (state)
                COLLECT: if (frame_begin) begin
                    start_pending <= start;
                    tile_x <= 0;
                    tile_y <= 0;
                    state <= CLEAR_TILE;
                end
                CLEAR_TILE: if (tile_cmd_ready) begin
                    cursor <= 0;
                    pixel_x <= 0;
                    pixel_y <= 0;
                    state <= primitive_count == 0 ? READ_PIXEL : FETCH_TRIANGLE;
                end
                FETCH_TRIANGLE: state <= POSITION;
                POSITION: state <= BOUNDS;
                BOUNDS: if (!outside_tile && (&in_range)) begin
                    state <= ISSUE;
                end else begin
                    if (!outside_tile)
                        frame_fault <= 1;
                    cursor <= cursor + 1'b1;
                    state <= cursor + 10'd1 == primitive_count ? READ_PIXEL : FETCH_TRIANGLE;
                end
                ISSUE: if (tile_cmd_ready) begin
                    cursor <= cursor + 1'b1;
                    state <= cursor + 10'd1 == primitive_count ? READ_PIXEL : FETCH_TRIANGLE;
                end
                READ_PIXEL: if (tile_cmd_ready)
                    state <= OUTPUT_PIXEL;
                OUTPUT_PIXEL: if (frame_valid && frame_ready) begin
                    pixel_x <= pixel_x + 1'b1;
                    if (&pixel_x)
                        pixel_y <= pixel_y + 1'b1;
                    if (&pixel_x && &pixel_y) begin
                        state <= CLEAR_TILE;
                        if (tile_x == 5'(TILES_X-1)) begin
                            tile_x <= 0;
                            tile_y <= tile_y + 1'b1;
                            if (tile_y == 4'(TILES_Y-1)) begin
                                frame_done <= 1;
                                state <= COLLECT;
                            end
                        end else tile_x <= tile_x + 1'b1;
                    end else state <= READ_PIXEL;
                end
                default: state <= COLLECT;
            endcase
        end
    end
endmodule
