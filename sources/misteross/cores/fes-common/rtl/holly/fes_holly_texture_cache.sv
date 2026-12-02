// One 32-bit VRAM word per line. Tags and data share a synchronous RAM.
module fes_holly_texture_cache (
    input  logic clk, reset, invalidate_all, write_valid,
    input  logic [22:2] write_word,
    input  logic request_valid,
    output logic request_ready,
    input  logic [22:1] request_address,
    output logic response_valid,
    output logic [15:0] response_data,
    output logic read_valid,
    input  logic read_ready,
    output logic [28:0] read_address,
    input  logic [31:0] read_data
);
    localparam int INDEX_BITS = 13;
    localparam int GROUP_BITS = 8;
    localparam int GROUP_SIZE = 1 << (INDEX_BITS - GROUP_BITS);
    localparam int TAG_BITS = 21 - INDEX_BITS;
    typedef enum logic [2:0] {IDLE, LOOKUP, CHECK_HIT, MISS, REFILL} state_t;
    state_t state;
    // Interleave 32 lines per group. A global flush clears only the group
    // flags. The first refill in a cleared group starts a fresh validity mask.
    logic [(1<<GROUP_BITS)-1:0] group_live;
    (* ramstyle = "M20K, no_rw_check" *)
    logic [GROUP_SIZE-1:0] valid_masks [1<<GROUP_BITS];
    logic [GROUP_SIZE-1:0] lookup_mask, refill_mask;
    (* ramstyle = "M20K, no_rw_check" *)
    logic [TAG_BITS+31:0] lines [1<<INDEX_BITS];
    logic [TAG_BITS+31:0] cache_line;
    logic [22:1] active_address;
    logic [INDEX_BITS-1:0] index, request_index;
    logic [31:0] fetched_word, response_word;
    logic hit, invalidated, fill, request, lookup_complete;

    // Fold word-address bits across rows so strided texture taps can coexist.
    // For a given high tag, this XOR is a one-to-one mapping of the low bits.
    function automatic logic [INDEX_BITS-1:0] line_index(input logic [22:2] word_addr);
        return INDEX_BITS'(word_addr ^ (word_addr >> 5));
    endfunction
    assign request_index = line_index(request_address[22:2]);
    assign index = line_index(active_address[22:2]);
    wire [GROUP_BITS-1:0] group_index = index[GROUP_BITS-1:0];
    wire [GROUP_BITS-1:0] write_group = GROUP_BITS'(line_index(write_word));
    wire [INDEX_BITS-GROUP_BITS-1:0] member = index[INDEX_BITS-1:GROUP_BITS];
    wire group_written = write_valid && write_group == group_index;
    assign invalidated = invalidate_all ||
                         (write_valid && write_word == active_address[22:2]);
    // Sample the write collision and tag together before advancing the lookup FSM.
    always_ff @(posedge clk) begin
        if (state == LOOKUP)
            hit <= group_live[group_index] && lookup_mask[member] && !invalidate_all && !group_written &&
                   cache_line[TAG_BITS+31:32] == active_address[22:INDEX_BITS+2];
    end
    assign request_ready = !reset && (state == IDLE || (state == CHECK_HIT && hit));
    assign request = request_valid && request_ready;
    assign lookup_complete = (state == CHECK_HIT && hit) || state == REFILL;
    assign response_word = state == REFILL ? fetched_word : cache_line[31:0];
    assign read_valid = !reset && state == MISS;
    assign read_address = {6'h08, active_address[22:2], 2'b0};
    assign fill = read_valid && read_ready;

    always_ff @(posedge clk) begin
        if (request) begin
            cache_line <= lines[request_index];
            lookup_mask <= valid_masks[request_index[GROUP_BITS-1:0]];
        end
        if (fill)
            lines[index] <= {active_address[22:INDEX_BITS+2], read_data};
    end

    always_comb begin
        refill_mask = group_live[group_index] && !group_written ? lookup_mask : '0;
        refill_mask[member] = 1'b1;
    end
    always_ff @(posedge clk) begin
        if (fill)
            valid_masks[group_index] <= refill_mask;
    end

    // Check concurrent VRAM writes before capturing the response. The
    // sampler consumes the registered texel independently of arbitration,
    // and the cache can accept the next address as it returns a hit.
    always_ff @(posedge clk) begin
        response_valid <= !reset && lookup_complete;
        if (lookup_complete)
            response_data <= active_address[1] ? response_word[31:16] : response_word[15:0];
    end

    always_ff @(posedge clk) begin
        if (reset || invalidate_all)
            group_live <= '0;
        else begin
            if (write_valid)
                group_live[write_group] <= 0;
            if (fill && !invalidated)
                group_live[group_index] <= 1;
        end

        if (reset) begin
            state <= IDLE;
        end else if (request) begin
            active_address <= request_address;
            state <= LOOKUP;
        end else begin
            case (state)
                LOOKUP: state <= CHECK_HIT;
                CHECK_HIT: state <= hit ? IDLE : MISS;
                MISS: if (fill) begin
                    fetched_word <= read_data;
                    state <= REFILL;
                end
                REFILL: state <= IDLE;
                default: ;
            endcase
        end
    end
endmodule
