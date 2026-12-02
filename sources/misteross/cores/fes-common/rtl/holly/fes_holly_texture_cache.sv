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
    localparam int INDEX_BITS = 8;
    localparam int TAG_BITS = 21 - INDEX_BITS;
    typedef enum logic [2:0] {IDLE, LOOKUP, CHECK_HIT, MISS, REFILL} state_t;
    state_t state;
    logic [(1<<INDEX_BITS)-1:0] line_valid;
    (* ramstyle = "M20K, no_rw_check" *)
    logic [TAG_BITS+31:0] lines [1<<INDEX_BITS];
    logic [TAG_BITS+31:0] cache_line;
    logic [22:1] active_address;
    logic [INDEX_BITS-1:0] index, request_index, write_index;
    logic [31:0] fetched_word, response_word;
    logic hit, invalidated, fill, request, lookup_complete;

    // Fold word-address bits across rows so strided texture taps can coexist.
    // For a given high tag, this XOR is a one-to-one mapping of the low bits.
    function automatic logic [INDEX_BITS-1:0] line_index(input logic [22:2] word_addr);
        return INDEX_BITS'(word_addr ^ (word_addr >> 5));
    endfunction
    assign request_index = line_index(request_address[22:2]);
    assign write_index = line_index(write_word);
    assign index = line_index(active_address[22:2]);
    assign invalidated = invalidate_all ||
                         (write_valid && write_word == active_address[22:2]);
    // Sample the write collision and tag together before advancing the lookup FSM.
    always_ff @(posedge clk) begin
        if (state == LOOKUP)
            hit <= line_valid[index] && !invalidated &&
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
        if (request)
            cache_line <= lines[request_index];
        if (fill)
            lines[index] <= {active_address[22:INDEX_BITS+2], read_data};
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
            line_valid <= '0;
        else begin
            if (write_valid)
                line_valid[write_index] <= 0;
            if (fill && !invalidated)
                line_valid[index] <= 1;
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
