// Programmed accesses share the physical G2 transport with the DMA engine.
// A programmed access occupies one beat and a DMA grant lasts one unit.
module fes_dreamcast_g2_bus (
    input  logic        clk, reset,
    input  logic        mem_valid,
    input  logic [28:2] mem_address,
    input  logic [3:0]  mem_rmask, mem_wstrb,
    input  logic [31:0] mem_wdata,
    output logic        selected, mem_ready, mem_rvalid,
    output logic [31:0] mem_rdata,
    output logic [4:0]  pio_timeout,
    input  logic        dma_valid, dma_write, dma_last,
    input  logic [1:0]  dma_channel,
    input  logic [28:0] dma_address,
    input  logic [31:0] dma_wdata,
    output logic        dma_ready,
    output logic [4:0]  dma_timeout,
    output logic        g2_valid, g2_write, g2_pio, g2_last,
    output logic [1:0]  g2_channel,
    output logic [28:0] g2_address,
    output logic [3:0]  g2_mask,
    output logic [31:0] g2_wdata,
    input  logic        g2_ready,
    input  logic [31:0] g2_rdata,
    input  logic [4:0]  g2_timeout
);
    typedef enum logic [1:0] {IDLE, PIO, DMA} owner_t;
    owner_t owner;
    logic pending, pio_write, endpoint_done, endpoint_error;
    logic [28:2] pio_address;
    logic [3:0] pio_mask;
    logic [31:0] pio_data;

    assign selected = mem_address[28:26] == 0 &&
                       (mem_address[24:11] == 14'h0c00 || // Modem
                        mem_address[24:15] == 10'h0e0 ||  // AICA registers
                        mem_address[24:3] == 22'h0e2000 || // AICA RTC
                        mem_address[24:21] == 4'h4 ||     // Wave RAM
                        mem_address[24]);                // Expansion
    assign mem_ready = g2_pio && endpoint_done;
    assign endpoint_error = |g2_timeout;
    assign endpoint_done = g2_valid && (g2_ready || endpoint_error);

    assign g2_pio = owner == PIO;
    assign g2_valid = !reset && (g2_pio ? pending : owner == DMA && dma_valid);
    assign g2_last = g2_pio || dma_last;
    assign g2_write = g2_pio ? pio_write : dma_write;
    assign g2_channel = g2_pio ? 2'd0 : dma_channel;
    assign g2_address = g2_pio ? {pio_address, 2'b0} : dma_address;
    assign g2_mask = g2_pio ? pio_mask : 4'hf;
    assign g2_wdata = g2_pio ? pio_data : dma_wdata;
    assign dma_ready = !reset && owner == DMA && g2_ready;
    assign dma_timeout = !reset && owner == DMA ? g2_timeout : 5'b0;

    always_ff @(posedge clk) begin
        mem_rvalid <= 0;
        pio_timeout <= 0;
        if (reset) begin
            owner <= IDLE;
            pending <= 0;
        end else begin
            if (mem_valid && selected && !pending) begin
                pending <= 1;
                pio_address <= mem_address;
                pio_write <= mem_wstrb != 0;
                pio_mask <= mem_wstrb != 0 ? mem_wstrb : mem_rmask;
                pio_data <= mem_wdata;
            end

            case (owner)
                IDLE: if (pending)
                    owner <= PIO;
                else if (dma_valid)
                    owner <= DMA;
                PIO: if (endpoint_done) begin
                    pio_timeout <= g2_timeout;
                    mem_rvalid <= !pio_write;
                    mem_rdata <= endpoint_error ? 32'hffff_ffff : g2_rdata;
                    pending <= 0;
                    owner <= dma_valid ? DMA : IDLE;
                end
                DMA: if (endpoint_done && (dma_last || endpoint_error))
                    owner <= pending ? PIO : IDLE;
                default: owner <= IDLE;
            endcase
        end
    end
endmodule
