// Headless read-only GD-ROM transport. The host polls one ordered PIO request
// and stages one DMA word at a time. All ports are on the Holly bus clock.
module fes_dreamcast_gdrom (
    input  logic clk, reset, running,
    input  logic [5:0] host_address,
    input  logic host_read, host_write,
    input  logic [3:0] host_byteenable,
    input  logic [31:0] host_writedata,
    output logic host_readdatavalid, host_writeresponsevalid,
    output logic [31:0] host_readdata,
    input  logic pio_valid,
    input  logic [7:0] pio_address,
    input  logic [3:0] pio_mask,
    input  logic pio_write,
    input  logic [31:0] pio_wdata,
    output logic pio_ready, pio_rvalid,
    output logic [31:0] pio_rdata,
    output logic irq, dma_valid,
    input  logic dma_ready,
    output logic [31:0] dma_data
);
    typedef enum logic [1:0] {IDLE, REQUEST, RESPONSE} pio_state_t;
    pio_state_t state;
    logic was_running, dma_pending, irq_pending;
    logic [15:0] epoch, request_token;
    logic [12:0] request_info;
    logic [31:0] request_data, pio_reply, dma_staging, consumed;
    wire host_full_write = host_write && host_byteenable == 4'hf;
    wire current_epoch = host_writedata[31:16] == epoch;

    assign pio_ready = running && state == RESPONSE;
    assign irq = running && irq_pending;
    // Fence the DMA queue during a task-file access so the software drive
    // observes already-accepted words before changing the command or resetting.
    assign dma_valid = running && dma_pending && state == IDLE && !pio_valid;

    always_ff @(posedge clk) begin
        if (reset) begin
            host_readdatavalid <= 0;
            host_writeresponsevalid <= 0;
            host_readdata <= 0;
        end else begin
            host_readdatavalid <= host_read;
            host_writeresponsevalid <= host_write;
            if (host_read) begin
                case (host_address)
                    'h00: host_readdata <= 32'h44434731; // DCG1
                    'h04: host_readdata <= {epoch, 13'b0, dma_pending, state == REQUEST, running};
                    'h08: host_readdata <= {request_token, 3'b0, request_info};
                    'h0c: host_readdata <= request_data;
                    'h1c: host_readdata <= consumed;
                    default: host_readdata <= 0;
                endcase
            end
        end
    end

    always_ff @(posedge clk) begin
        if (reset) begin
            state <= IDLE;
            was_running <= 0;
            epoch <= 0;
            request_token <= 0;
            request_info <= 0;
            request_data <= 0;
            pio_reply <= 0;
            pio_rvalid <= 0;
            pio_rdata <= 0;
            dma_pending <= 0;
            dma_staging <= 0;
            dma_data <= 0;
            consumed <= 0;
            irq_pending <= 0;
        end else begin
            was_running <= running;
            pio_rvalid <= 0;
            if (running != was_running)
                epoch <= epoch + 1'b1;
            if (!running) begin
                state <= IDLE;
                dma_pending <= 0;
                irq_pending <= 0;
            end else begin
                case (state)
                    IDLE: if (pio_valid) begin
                        request_token <= request_token + 1'b1;
                        request_info <= {pio_write, pio_mask, pio_address};
                        request_data <= pio_wdata;
                        state <= REQUEST;
                    end
                    REQUEST: if (host_full_write && host_address == 'h14 &&
                                 host_writedata[31:16] == request_token) begin
                        irq_pending <= host_writedata[0];
                        if (host_writedata[1])
                            dma_pending <= 0;
                        state <= RESPONSE;
                    end
                    RESPONSE: if (pio_valid) begin
                        pio_rvalid <= !request_info[12];
                        pio_rdata <= pio_reply;
                        state <= IDLE;
                    end
                    default: state <= IDLE;
                endcase
                if (host_full_write) begin
                    case (host_address)
                        'h10: pio_reply <= host_writedata;
                        'h18: dma_staging <= host_writedata;
                        'h20: if (current_epoch && !dma_pending && state == IDLE && !pio_valid) begin
                            dma_pending <= 1;
                            dma_data <= dma_staging;
                        end
                        'h24: if (current_epoch)
                            irq_pending <= host_writedata[0];
                        default: ;
                    endcase
                end
                if (dma_valid && dma_ready) begin
                    dma_pending <= 0;
                    consumed <= consumed + 1'b1;
                end
            end
        end
    end
endmodule
