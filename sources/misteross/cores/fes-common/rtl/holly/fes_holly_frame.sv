// Tile frame renderer. Store complete TA triangles, then visit each tile
// and stream its RGB565 pixels with explicit screen-space coordinates.
module fes_holly_frame #(
    parameter int TILES_X = 20,
    parameter int TILES_Y = 15
) (
    input  logic clk, reset, ta_reset, list_init, start,
    input  logic [3:0] list_context, render_context,
    input  logic ta_valid, ta_last,
    output logic ta_ready,
    input  logic [31:0] ta_data,
    output logic [4:0] list_done,
    output logic parameter_progress,
    output logic [31:0] parameter_bytes,
    output logic [9:0] primitive_count,
    output logic frame_begin, frame_valid, frame_done, fault,
    input  logic frame_ready, texture_half_offset, texture_invalidate, texture_write,
    input  logic [22:2] texture_write_word,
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
    logic [2:0][23:0] triangle_rgb;
    logic [107:0] attributes, stored_attributes;
    logic [63:0] material, stored_material;
    logic signed [2:0][17:0] triangle_u, triangle_v;
    // TA_ISP_BASE and PARAM_BASE independently select the two outstanding
    // parameter regions. Reinitializing the next region must preserve the
    // completed lists waiting for STARTRENDER in the other region.
    (* ramstyle = "M20K, no_rw_check" *) logic [356:0] scene [1024];
    logic [1:0] context_valid, init_matches, render_matches;
    logic [3:0] context_tags [2];
    logic [3:0] pending_list_context, pending_render_context, init_context;
    logic init_bank, submit_bank, render_bank;
    logic [9:0] counts [2];
    logic [9:0] submit_count, selected_count, render_count;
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

    assign init_context = list_init ? list_context : pending_list_context;
    for (genvar bank = 0; bank < 2; ++bank) begin : contexts
        assign init_matches[bank] = context_valid[bank] && context_tags[bank] == init_context;
        assign render_matches[bank] = context_valid[bank] && context_tags[bank] == pending_render_context;
    end
    assign init_bank = |init_matches ? init_matches[1] : !submit_bank;
    assign submit_count = counts[submit_bank];
    assign selected_count = |render_matches ? counts[render_matches[1]] : 10'd0;
    assign primitive_count = frame_begin ? selected_count : render_count;
    assign reset_lists = state == COLLECT && (list_init || init_pending);
    assign decoder_valid = ta_valid && state == COLLECT && !reset_lists &&
                           !(start_pending && ta_idle);
    assign ta_ready = decoder_ready && state == COLLECT && !reset_lists &&
                      !(start_pending && ta_idle);
    assign triangle_ready = state == COLLECT && !ta_reset && !reset_lists;
    assign fault = ta_fault || frame_fault;
    assign frame_begin = !reset && state == COLLECT && start_pending && ta_idle && !reset_lists;

    fes_holly_ta decoder (
        .clk, .reset(reset || ta_reset || reset_lists), .valid(decoder_valid), .last(ta_last),
        .ready(decoder_ready), .idle(ta_idle), .data(ta_data),
        .triangle_valid, .triangle_ready, .triangle, .material, .triangle_rgb, .triangle_u, .triangle_v, .list_done,
        .fault(ta_fault), .parameter_progress, .parameter_bytes
    );

    // A scene entry holds UVs for textures or three RGB888 vertex colors.
    assign attributes = material[63] ? {triangle_u, triangle_v} : {36'b0, triangle_rgb};
    always_ff @(posedge clk) begin
        if (triangle_valid && triangle_ready && !submit_count[9])
            scene[{submit_bank, submit_count[8:0]}] <= {material, attributes, triangle};
        if (state == FETCH_TRIANGLE)
            {stored_material, stored_attributes, stored} <= scene[{render_bank, cursor[8:0]}];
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
        .tri_u(stored_attributes[107:54]), .tri_v(stored_attributes[53:0]), .tri_rgb(stored_attributes[71:0]), .material(stored_material),
        .texture_half_offset, .texture_invalidate, .texture_write, .texture_write_word,
        .texture_valid, .texture_ready, .texture_address, .texture_data,
        .pixel_valid(tile_pixel_valid), .pixel_ready(tile_pixel_ready),
        .pixel_color(frame_color), .pixel_depth(unused_pixel_depth)
    );

    always_ff @(posedge clk) begin
        frame_done <= 0;
        if (reset) begin
            state <= COLLECT;
            start_pending <= 0;
            init_pending <= 0;
            submit_bank <= 0;
            render_bank <= 0;
            render_count <= 0;
            counts[0] <= 0;
            counts[1] <= 0;
            context_valid <= 2'b01;
            context_tags[0] <= 0;
            context_tags[1] <= 0;
            frame_fault <= 0;
        end else begin
            if (start) begin
                start_pending <= 1;
                pending_render_context <= render_context;
            end
            if (list_init && state != COLLECT) begin
                init_pending <= 1;
                pending_list_context <= list_context;
            end
            if (reset_lists) begin
                init_pending <= 0;
                submit_bank <= init_bank;
                counts[init_bank] <= 0;
                context_valid[init_bank] <= 1;
                context_tags[init_bank] <= init_context;
                frame_fault <= 0;
            end else if (triangle_valid && triangle_ready) begin
                if (!submit_count[9])
                    counts[submit_bank] <= submit_count + 1'b1;
                else
                    frame_fault <= 1;
            end

            case (state)
                COLLECT: if (frame_begin) begin
                    start_pending <= start;
                    render_bank <= render_matches[1];
                    render_count <= selected_count;
                    tile_x <= 0;
                    tile_y <= 0;
                    state <= CLEAR_TILE;
                end
                CLEAR_TILE: if (tile_cmd_ready) begin
                    cursor <= 0;
                    pixel_x <= 0;
                    pixel_y <= 0;
                    state <= render_count == 0 ? READ_PIXEL : FETCH_TRIANGLE;
                end
                FETCH_TRIANGLE: state <= POSITION;
                POSITION: state <= BOUNDS;
                BOUNDS: if (!outside_tile && (&in_range)) begin
                    state <= ISSUE;
                end else begin
                    if (!outside_tile)
                        frame_fault <= 1;
                    cursor <= cursor + 1'b1;
                    state <= cursor + 10'd1 == render_count ? READ_PIXEL : FETCH_TRIANGLE;
                end
                ISSUE: if (tile_cmd_ready) begin
                    cursor <= cursor + 1'b1;
                    state <= cursor + 10'd1 == render_count ? READ_PIXEL : FETCH_TRIANGLE;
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
