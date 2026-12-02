// SPDX-License-Identifier: MIT
// Physical PC/AT memory bus for the DE25 machine. The CPU presents an
// unaligned value and a low-justified byte mask. The legacy VGA port takes
// aligned words with lane enables. DMA addresses bypass the CPU's A20 mask.
module pcp5_at_memory #(
    parameter bit EMS = 0,
    parameter logic [31:0] RAM_BASE = 32'h3400_0000
) (
    input logic clk, reset, hold, a20m,
    output logic idle, cpu_inflight,
    input logic [31:0] pc,
    output logic [127:0] insn_bytes,
    output logic [4:0] insn_count,
    output logic fetch_mmio,
    input logic cpu_valid, cpu_write,
    input logic [31:0] cpu_addr, cpu_wdata,
    input logic [3:0] cpu_be,
    output logic cpu_ready,
    output logic [31:0] cpu_rdata,
    input logic dma_valid, dma_write,
    input logic [23:0] dma_addr,
    input logic [7:0] dma_wdata,
    output logic dma_done,
    output logic [7:0] dma_rdata,
    output logic mmio_valid, mmio_write,
    output logic [17:0] mmio_addr,
    output logic [31:0] mmio_wdata,
    output logic [3:0] mmio_be,
    input logic mmio_ready, mmio_rvalid,
    input logic [31:0] mmio_rdata,
    output logic [27:0] av_address,
    output logic av_read, av_write,
    output logic [15:0] av_be,
    output logic [127:0] av_wdata,
    input logic av_wait, av_rvalid,
    input logic [127:0] av_rdata
);
    function automatic logic [31:0] physical(input logic [31:0] address, input logic mask20);
        if (&address[31:16]) return {16'h000f,address[15:0]};
        return {address[31:21],address[20] && !mask20,address[19:0]};
    endfunction
    typedef enum logic [1:0] {RAM, ROM, DEVICE, OPEN_BUS} kind_t;
    function automatic kind_t kind(input logic [31:0] address);
        if (|address[31:24]) return OPEN_BUS;
        if (address[23:16] == 8'h0a || address[23:16] == 8'h0b ||
            (EMS && address[23:16] == 8'h0e)) return DEVICE;
        if (address[23:16] == 8'h0f || address[23:15] == 9'h018) return ROM;
        return RAM;
    endfunction

    logic fetch_request, cache_if_ready, store_pulse, cache_idle;
    logic [27:0] fetch_line, store_line, ram_line;
    logic [127:0] cache_if_data;
    wire [31:0] head = physical({pc[31:4],4'd0},a20m);
    wire [31:0] ahead = physical({pc[31:4]+28'd1,4'd0},a20m);
    wire kind_t if_kind = kind({fetch_line,4'd0});
    assign fetch_mmio = kind(head) == DEVICE;
    // Speculative lookahead must never read side-effecting VGA registers.
    // The core exposes execution from that aperture as an unsupported fetch.
    wire if_cached = if_kind == RAM || if_kind == ROM;
    pcp5_fetch_window fetch (
        .clk,.reset,.pc,.head(head[31:4]),.ahead(ahead[31:4]),
        .snoop(1'b0),.snoop_line(28'd0),.store_pulse,.store_line,
        .data_valid(cpu_valid),.data_ready(cpu_ready),
        .if_valid(fetch_request),.requested_line(fetch_line),
        .if_ready(if_cached ? cache_if_ready : if_kind == OPEN_BUS),
        .if_data(if_cached ? cache_if_data : {128{1'b1}}),.insn_bytes,.insn_count
    );

    typedef enum logic [1:0] {AVAILABLE, TRANSFER, MMIO_RESPONSE, CPU_READ_RESPONSE} phase_t;
    phase_t phase;
    logic master_dma, store, mask_a20, split;
    assign cpu_inflight = phase != AVAILABLE && !master_dma;
    logic [1:0] index;
    logic [3:0] enables;
    logic [31:0] raw, wdata, assembled;
    // Each CPU operand is at most four bytes. Split on a 4 KiB boundary
    // before translating either side. VGA takes one dword address and four
    // ordered byte enables. Requests crossing that word use the byte walker.
    wire crosses_word = (cpu_be[2] && |cpu_addr[1:0]) ||
                        (cpu_be[1] && &cpu_addr[1:0]);
    wire [31:0] byte_address = raw + {30'd0,index};
    wire [31:0] pa = physical(byte_address,mask_a20);
    wire kind_t region = kind(pa);
    wire [7:0] byte_wdata = 8'(wdata >> {index,3'd0});
    wire [3:0] remaining = enables >> index;
    wire last = !split || remaining[3:1] == 0;
    wire cacheable = region == RAM || (region == ROM && !store);
    logic ram_ready;
    logic [31:0] ram_rdata;
    assign mmio_addr = pa[19:2];
    assign mmio_be = (split ? 4'b0001 : enables) << pa[1:0];
    assign mmio_write = store;
    assign mmio_valid = phase == TRANSFER && region == DEVICE;
    assign mmio_wdata = split ? {4{byte_wdata}} : (wdata << {pa[1:0],3'd0});
    wire mmio_accept = mmio_valid && mmio_ready;
    wire mmio_finished = (mmio_accept && (store || mmio_rvalid)) ||
                         (phase == MMIO_RESPONSE && mmio_rvalid);
    wire finished = mmio_finished ||
                    (phase == TRANSFER && (cacheable ? ram_ready : region != DEVICE));
    wire [31:0] mmio_value = mmio_rdata >> {pa[1:0],3'd0};
    wire [31:0] value = cacheable ? ram_rdata :
                        region == DEVICE ? mmio_value : 32'hffff_ffff;
    wire [31:0] result = split ? assembled | ({24'd0,value[7:0]} << {index,3'd0}) : value;
    // A single cache transfer already returns registered data. Latch the
    // other CPU reads before writeback so VGA lane alignment, open-bus
    // selection and cross-page assembly do not feed scalar execute directly.
    wire stage_read = !master_dma && !store && (split || !cacheable);
    assign cpu_rdata = phase == CPU_READ_RESPONSE ? assembled : ram_rdata;
    assign dma_rdata = result[7:0];
    assign cpu_ready = phase == CPU_READ_RESPONSE || (finished && last && !master_dma && !stage_read);
    assign dma_done = finished && last && master_dma;
    // An acknowledge is sampled at the edge ending TRANSFER. A held request
    // can repeat only when its master presents the next transaction.
    always_ff @(posedge clk) begin
        if (reset) phase <= AVAILABLE;
        else case (phase)
            AVAILABLE: if (!hold && (dma_valid || cpu_valid)) begin
                phase <= TRANSFER;
                master_dma <= dma_valid;
                store <= dma_valid ? dma_write : cpu_write;
                mask_a20 <= !dma_valid && a20m;
                raw <= dma_valid ? {8'd0,dma_addr} : cpu_addr;
                enables <= dma_valid ? 4'd1 : cpu_be;
                wdata <= dma_valid ? {24'd0,dma_wdata} : cpu_wdata;
                // A valid CPU operand has a contiguous mask 1, 3 or F.
                split <= !dma_valid && crosses_word && (cpu_addr[11:2] == 10'h3ff ||
                                       kind(physical(cpu_addr,a20m)) == DEVICE);
                index <= 0;
                assembled <= 0;
            end
            TRANSFER, MMIO_RESPONSE: begin
                if (mmio_accept && !store && !mmio_rvalid) phase <= MMIO_RESPONSE;
                if (finished) begin
                    if (last && stage_read) begin
                        assembled <= result;
                        phase <= CPU_READ_RESPONSE;
                    end else if (last) phase <= AVAILABLE;
                    else begin
                        phase <= TRANSFER;
                        index <= index + 1'b1;
                        assembled <= result;
                    end
                end
            end
            CPU_READ_RESPONSE: phase <= AVAILABLE;
            default: phase <= AVAILABLE;
        endcase
    end
    assign idle = phase == AVAILABLE && cache_idle;
    assign av_address = RAM_BASE[31:4] + ram_line;
    // Start the synchronous tag/data lookup as the AT arbiter selects its
    // next owner. TRANSFER still qualifies every memory transaction; this
    // saves a lookup cycle on hits without starting a speculative bus read.
    // The physical transfer address remains registered for tag comparison,
    // split-access completion and the address sent to DDR.
    wire [31:0] lookup_addr = phase == AVAILABLE ?
        (dma_valid ? {8'd0,dma_addr} : physical(cpu_addr,a20m)) : pa;
    pcp5_ram ram (
        .clk,.reset,.idle(cache_idle),
        .if_valid(fetch_request && if_cached && !hold),.if_line(fetch_line),
        .if_ready(cache_if_ready),.if_data(cache_if_data),
        .d_valid(phase == TRANSFER && cacheable),.d_write(store),.d_addr(pa),.d_prefetch_line(lookup_addr[31:4]),
        .d_wdata(split ? {24'd0,byte_wdata} : wdata),.d_be(split ? 4'd1 : enables),
        .d_ready(ram_ready),.d_rdata(ram_rdata),
        .snoop(1'b0),.snoop_line(28'd0),.store_pulse,.store_line,
        .av_address(ram_line),.av_read,.av_write,.av_be,.av_wdata,.av_wait,.av_rvalid,.av_rdata
    );
endmodule
