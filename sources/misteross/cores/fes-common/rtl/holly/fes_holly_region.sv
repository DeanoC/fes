// Walk the software-built region array, then the TA's linked object lists.
module fes_holly_region (
    input logic clk, reset, start,
    input logic [22:0] region_base,
    input logic [3:0] render_context,
    input logic six_words,
    output logic valid,
    output logic [22:0] address,
    input logic ready,
    input logic [31:0] rdata,
    output logic clear_tile, draw, write_tile, done, fault,
    input logic accepted,
    output logic [5:0] tile_x, tile_y,
    output logic [184:0] triangle,
    output logic [67:0] material,
    output logic [2:1][31:0] argb,
    output logic [2:0][23:0] offset_rgb,
    output logic [2:0][17:0] u,v
);
    import fes_holly_coords::*;
    typedef enum logic [3:0] {IDLE, REGION, CLEAR, POINTER, OBJECT, SELECT_TRI,
        HEADER, VERTEX, DRAW, NEXT_LIST, WRITEOUT, NEXT_REGION, FINISH, FAILED} state_t;
    state_t state;
    logic [22:0] region_ptr, object_ptr, block_ptr, word_ptr;
    logic [22:0] origin;
    logic [2:0] list_word, field_index, skip;
    logic [1:0] vertex_index, header_word;
    logic [2:0] tri_index;
    logic [5:0] mask_bits;
    logic six, last_region, no_writeout;
    logic [31:0] isp,tsp,tcw;
    logic [2:0][31:0] colors;
    logic [2:0][15:0] x,y;
    logic [2:0][23:0] z;
    logic [15:0] flat_rgb;
    assign flat_rgb = {colors[2][23:19],colors[2][15:10],colors[2][7:3]};
    assign triangle = {isp[31:29]==6,flat_rgb,z,y,x};
    assign material = {tcw[28:27],tcw[26],list_word == 3 && (!isp[25] || isp[23]),
                       isp[25],isp[25] ? tsp[13] : isp[23],tsp[18:15],tsp[5:0],
                       isp[23] ? colors[0] : colors[2],tcw[19:0]};
    logic [2:0][23:0] offsets;
    assign offset_rgb = isp[24] && skip == 4 ? offsets : '0;
    assign argb = colors[2:1];
    assign clear_tile = state == CLEAR;
    assign draw = state == DRAW;
    assign write_tile = state == WRITEOUT;
    assign done = state == FINISH;
    assign fault = state == FAILED;
    assign valid = state inside {REGION, POINTER, OBJECT, HEADER, VERTEX};
    always_comb case (state)
        REGION: address = region_ptr;
        POINTER: address = region_ptr + (23'(list_word)<<2);
        OBJECT: address = object_ptr;
        default: address = word_ptr;
    endcase

    always_ff @(posedge clk) begin
        if (reset) state <= IDLE;
        else case (state)
            IDLE: if (start) begin
                region_ptr <= region_base;
                origin <= {render_context[2:0],20'd0};
                six <= six_words;
                state <= REGION;
            end
            REGION: if (ready) begin
                tile_x <= rdata[7:2];
                tile_y <= rdata[13:8];
                last_region <= rdata[31];
                no_writeout <= rdata[28];
                list_word <= 1;
                state <= rdata[30] ? POINTER : CLEAR;
            end
            CLEAR: if (accepted) state <= POINTER;
            POINTER: if (ready) begin
                object_ptr <= rdata[22:0];
                state <= rdata[31] ? NEXT_LIST : OBJECT;
            end
            OBJECT: if (ready) begin
                if (rdata[31:29] == 7) begin
                    object_ptr <= rdata[22:0];
                    if (rdata[28]) state <= NEXT_LIST;
                end else if (!rdata[31] && (list_word inside {1,3}) && (rdata[23:21] inside {1,3,4})) begin
                    object_ptr <= object_ptr + 4;
                    mask_bits <= rdata[30:25];
                    skip <= rdata[23:21];
                    tri_index <= 0;
                    block_ptr <= origin + {rdata[20:0],2'b00};
                    word_ptr <= origin + {rdata[20:0],2'b00};
                    header_word <= 0;
                    state <= HEADER;
                end else state <= FAILED;
            end
            HEADER: if (ready) begin
                case (header_word)
                    0: isp <= rdata;
                    1: tsp <= rdata;
                    default: tcw <= rdata;
                endcase
                word_ptr <= word_ptr + 4;
                header_word <= header_word + 1'b1;
                if (header_word == 2) state <= SELECT_TRI;
            end
            SELECT_TRI: if (mask_bits == 0) state <= OBJECT;
            else if (!mask_bits[5]) begin
                mask_bits <= mask_bits << 1;
                tri_index <= tri_index + 1'b1;
            end else begin
                word_ptr <= block_ptr + 23'd12 + 23'(tri_index) * ((23'(skip)+3)<<2);
                vertex_index <= 0;
                field_index <= 0;
                state <= VERTEX;
            end
            VERTEX: if (ready) begin
                word_ptr <= word_ptr + 4;
                case (field_index)
                    0: x[vertex_index] <= 16'(scaled(rdata,4));
                    1: y[vertex_index] <= 16'(scaled(rdata,4));
                    2: z[vertex_index] <= 24'(scaled(rdata,16));
                    3: if (isp[25]) u[vertex_index] <= uv_fixed(rdata);
                       else colors[vertex_index] <= rdata;
                    4: v[vertex_index] <= uv_fixed(rdata);
                    5: colors[vertex_index] <= rdata;
                    6: offsets[vertex_index] <= rdata[23:0];
                    default: ;
                endcase
                if (field_index == skip+3'd2) begin
                    field_index <= 0;
                    vertex_index <= vertex_index + 1'b1;
                    if (vertex_index == 2) state <= DRAW;
                end else field_index <= field_index + 1'b1;
            end
            DRAW: if (accepted) begin
                mask_bits <= mask_bits << 1;
                tri_index <= tri_index + 1'b1;
                state <= SELECT_TRI;
            end
            NEXT_LIST: if (list_word == (six ? 5 : 4))
                state <= no_writeout ? NEXT_REGION : WRITEOUT;
            else begin
                list_word <= list_word + 1'b1;
                state <= POINTER;
            end
            WRITEOUT: if (accepted) state <= NEXT_REGION;
            NEXT_REGION: begin
                region_ptr <= region_ptr + (six ? 23'd24 : 23'd20);
                state <= last_region ? FINISH : REGION;
            end
            FINISH: state <= IDLE;
            default: ;
        endcase
    end
    wire unused_fields = &{1'b0, render_context[3],isp,tsp,tcw};
endmodule
