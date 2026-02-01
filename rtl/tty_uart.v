// TTY-to-UART Bridge
// Converts PDP-8/S TTY/KBD handshake interface into standard 8N1 UART.
// TX: Accepts tty_data_valid pulse + tty_data byte, serializes out uart_tx.
// RX: Deserializes uart_rx, presents kbd_data + kbd_data_valid to CPU.

module tty_uart #(
    parameter CLK_FREQ  = 50_000_000,
    parameter BAUD_RATE = 115200
)(
    input  wire       clk,
    input  wire       rst_n,

    input  wire       tty_data_valid,   // 1-clk pulse from CPU
    input  wire [7:0] tty_data,
    output wire       tty_ready,        // high when TX idle

    output reg        kbd_data_valid,   // high = char available
    output reg  [7:0] kbd_data,
    input  wire       kbd_data_read,    // 1-clk pulse from CPU

    output reg        uart_tx,
    input  wire       uart_rx
);

    /* verilator lint_off WIDTHTRUNC */
    localparam [15:0] CLKS_PER_BIT = CLK_FREQ / BAUD_RATE;
    /* verilator lint_on WIDTHTRUNC */

    // UART TX
    localparam [1:0]
        TX_IDLE  = 2'd0,
        TX_START = 2'd1,
        TX_DATA  = 2'd2,
        TX_STOP  = 2'd3;

    reg [1:0]  tx_state;
    reg [15:0] tx_clk_cnt;
    reg [2:0]  tx_bit_idx;
    reg [7:0]  tx_shift;

    assign tty_ready = (tx_state == TX_IDLE);

    always @(posedge clk or negedge rst_n) begin
        if (!rst_n) begin
            tx_state   <= TX_IDLE;
            tx_clk_cnt <= 16'd0;
            tx_bit_idx <= 3'd0;
            tx_shift   <= 8'd0;
            uart_tx    <= 1'b1;
        end else begin
            case (tx_state)
                TX_IDLE: begin
                    uart_tx <= 1'b1;
                    if (tty_data_valid) begin
                        tx_shift   <= tty_data;
                        tx_state   <= TX_START;
                        tx_clk_cnt <= 16'd0;
                    end
                end

                TX_START: begin
                    uart_tx <= 1'b0;
                    if (tx_clk_cnt == CLKS_PER_BIT - 1) begin
                        tx_clk_cnt <= 16'd0;
                        tx_bit_idx <= 3'd0;
                        tx_state   <= TX_DATA;
                    end else begin
                        tx_clk_cnt <= tx_clk_cnt + 16'd1;
                    end
                end

                TX_DATA: begin
                    uart_tx <= tx_shift[0];
                    if (tx_clk_cnt == CLKS_PER_BIT - 1) begin
                        tx_clk_cnt <= 16'd0;
                        tx_shift   <= {1'b0, tx_shift[7:1]};
                        if (tx_bit_idx == 3'd7) begin
                            tx_state <= TX_STOP;
                        end else begin
                            tx_bit_idx <= tx_bit_idx + 3'd1;
                        end
                    end else begin
                        tx_clk_cnt <= tx_clk_cnt + 16'd1;
                    end
                end

                TX_STOP: begin
                    uart_tx <= 1'b1;
                    if (tx_clk_cnt == CLKS_PER_BIT - 1) begin
                        tx_state   <= TX_IDLE;
                        tx_clk_cnt <= 16'd0;
                    end else begin
                        tx_clk_cnt <= tx_clk_cnt + 16'd1;
                    end
                end
            endcase
        end
    end

    // UART RX
    localparam [1:0]
        RX_IDLE  = 2'd0,
        RX_START = 2'd1,
        RX_DATA  = 2'd2,
        RX_STOP  = 2'd3;

    reg rx_sync_0, rx_sync_1;
    wire rx_in;
    always @(posedge clk or negedge rst_n) begin
        if (!rst_n) begin
            rx_sync_0 <= 1'b1;
            rx_sync_1 <= 1'b1;
        end else begin
            rx_sync_0 <= uart_rx;
            rx_sync_1 <= rx_sync_0;
        end
    end
    assign rx_in = rx_sync_1;

    reg [1:0]  rx_state;
    reg [15:0] rx_clk_cnt;
    reg [2:0]  rx_bit_idx;
    reg [7:0]  rx_shift;

    always @(posedge clk or negedge rst_n) begin
        if (!rst_n) begin
            rx_state      <= RX_IDLE;
            rx_clk_cnt    <= 16'd0;
            rx_bit_idx    <= 3'd0;
            rx_shift      <= 8'd0;
            kbd_data_valid <= 1'b0;
            kbd_data       <= 8'd0;
        end else begin
            // Clear kbd_data_valid when CPU reads the byte
            if (kbd_data_read) begin
                kbd_data_valid <= 1'b0;
            end

            case (rx_state)
                RX_IDLE: begin
                    if (rx_in == 1'b0) begin
                        // Falling edge — potential start bit
                        rx_state   <= RX_START;
                        rx_clk_cnt <= 16'd0;
                    end
                end

                RX_START: begin
                    if (rx_clk_cnt == (CLKS_PER_BIT / 2) - 1) begin
                        if (rx_in == 1'b0) begin
                            rx_clk_cnt <= 16'd0;
                            rx_bit_idx <= 3'd0;
                            rx_state   <= RX_DATA;
                        end else begin
                            rx_state <= RX_IDLE;
                        end
                    end else begin
                        rx_clk_cnt <= rx_clk_cnt + 16'd1;
                    end
                end

                RX_DATA: begin
                    if (rx_clk_cnt == CLKS_PER_BIT - 1) begin
                        rx_clk_cnt <= 16'd0;
                        rx_shift   <= {rx_in, rx_shift[7:1]}; // LSB first
                        if (rx_bit_idx == 3'd7) begin
                            rx_state <= RX_STOP;
                        end else begin
                            rx_bit_idx <= rx_bit_idx + 3'd1;
                        end
                    end else begin
                        rx_clk_cnt <= rx_clk_cnt + 16'd1;
                    end
                end

                RX_STOP: begin
                    if (rx_clk_cnt == CLKS_PER_BIT - 1) begin
                        if (rx_in == 1'b1 && !kbd_data_valid) begin
                            kbd_data       <= rx_shift;
                            kbd_data_valid <= 1'b1;
                        end
                        rx_state   <= RX_IDLE;
                        rx_clk_cnt <= 16'd0;
                    end else begin
                        rx_clk_cnt <= rx_clk_cnt + 16'd1;
                    end
                end
            endcase
        end
    end

endmodule
