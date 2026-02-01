module pdp8s_top #(
    parameter CLK_FREQ  = 50_000_000,
    parameter BAUD_RATE = 115200
)(
    input  wire        clk,
    input  wire        rst_n,

    input  wire        mem_load_en,
    input  wire [11:0] mem_load_addr,
    input  wire [11:0] mem_load_data,

    output wire        uart_tx,
    input  wire        uart_rx,

    input  wire [11:0] sr,

    output wire [11:0] dbg_ac,
    output wire        dbg_link,
    output wire [11:0] dbg_pc,
    output wire [11:0] dbg_ma,
    output wire [11:0] dbg_mb,
    output wire [11:0] dbg_ir,
    output wire        dbg_halted,
    output wire [4:0]  dbg_state
);

    wire       tty_data_valid;
    wire [7:0] tty_data;
    wire       tty_ready;
    wire       kbd_data_valid;
    wire [7:0] kbd_data;
    wire       kbd_data_read;

    pdp8s cpu (
        .clk            (clk),
        .rst_n          (rst_n),
        .mem_load_en    (mem_load_en),
        .mem_load_addr  (mem_load_addr),
        .mem_load_data  (mem_load_data),
        .tty_data_valid (tty_data_valid),
        .tty_data       (tty_data),
        .tty_ready      (tty_ready),
        .kbd_data_valid (kbd_data_valid),
        .kbd_data       (kbd_data),
        .kbd_data_read  (kbd_data_read),
        .dbg_ac         (dbg_ac),
        .dbg_link       (dbg_link),
        .dbg_pc         (dbg_pc),
        .dbg_ma         (dbg_ma),
        .dbg_mb         (dbg_mb),
        .dbg_ir         (dbg_ir),
        .dbg_halted     (dbg_halted),
        .dbg_state      (dbg_state),
        .sr             (sr)
    );

    tty_uart #(
        .CLK_FREQ  (CLK_FREQ),
        .BAUD_RATE (BAUD_RATE)
    ) uart (
        .clk            (clk),
        .rst_n          (rst_n),
        .tty_data_valid (tty_data_valid),
        .tty_data       (tty_data),
        .tty_ready      (tty_ready),
        .kbd_data_valid (kbd_data_valid),
        .kbd_data       (kbd_data),
        .kbd_data_read  (kbd_data_read),
        .uart_tx        (uart_tx),
        .uart_rx        (uart_rx)
    );

endmodule
