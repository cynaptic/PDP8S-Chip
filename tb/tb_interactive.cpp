#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <queue>
#include <vector>
#include <unistd.h>
#include <termios.h>
#include <fcntl.h>
#include <signal.h>
#include "Vpdp8s_top.h"
#include "Vpdp8s_top___024root.h"
#include "verilated.h"

static const int CLKS_PER_BIT = 50000000 / 115200; // 434

static Vpdp8s_top *dut;
static vluint64_t sim_time = 0;
static volatile sig_atomic_t quit = 0;

// Saved terminal state for cleanup
static struct termios orig_termios;
static int orig_fcntl_flags;
static bool terminal_configured = false;

// Terminal setup / teardown

static void restore_terminal() {
    if (terminal_configured) {
        tcsetattr(STDIN_FILENO, TCSANOW, &orig_termios);
        fcntl(STDIN_FILENO, F_SETFL, orig_fcntl_flags);
        terminal_configured = false;
        write(STDOUT_FILENO, "\r\n", 2);
    }
}

static void signal_handler(int) {
    quit = 1;
}

static void setup_terminal() {
    tcgetattr(STDIN_FILENO, &orig_termios);
    orig_fcntl_flags = fcntl(STDIN_FILENO, F_GETFL);
    terminal_configured = true;
    atexit(restore_terminal);

    struct sigaction sa = {};
    sa.sa_handler = signal_handler;
    sigemptyset(&sa.sa_mask);
    sa.sa_flags = 0;
    sigaction(SIGINT, &sa, nullptr);
    sigaction(SIGTERM, &sa, nullptr);

    struct termios raw = orig_termios;
    raw.c_iflag &= ~(ICRNL | IXON);
    raw.c_oflag &= ~(OPOST);
    raw.c_lflag &= ~(ECHO | ICANON | IEXTEN);
    // Keep ISIG so Ctrl-C raises SIGINT
    raw.c_cc[VMIN] = 0;
    raw.c_cc[VTIME] = 0;
    tcsetattr(STDIN_FILENO, TCSANOW, &raw);

    fcntl(STDIN_FILENO, F_SETFL, orig_fcntl_flags | O_NONBLOCK);
}

// Clock tick (no VCD tracing)

static void tick() {
    dut->clk = 0;
    dut->eval();
    sim_time++;
    dut->clk = 1;
    dut->eval();
    sim_time++;
}

// Memory loading helpers

static void load_word(int addr, int data) {
    dut->rst_n = 0;
    dut->mem_load_en = 1;
    dut->mem_load_addr = addr & 0xFFF;
    dut->mem_load_data = data & 0xFFF;
    tick();
    dut->mem_load_en = 0;
    dut->rst_n = 1;
    tick();
}

static void load_program(int start_addr, const std::vector<int>& prog) {
    for (size_t i = 0; i < prog.size(); i++) {
        load_word(start_addr + (int)i, prog[i]);
    }
}

static void full_reset() {
    dut->rst_n = 0;
    dut->mem_load_en = 0;
    dut->uart_rx = 1; // idle high
    dut->sr = 0;
    for (int i = 0; i < 10; i++) tick();
    dut->rst_n = 1;
    tick();
}

// Non-blocking UART RX driver (stdin → uart_rx pin)

class UartRxDriver {
public:
    enum Phase { IDLE, START, DATA, STOP };

    UartRxDriver() : phase(IDLE), counter(0), bit_index(0), current_byte(0) {}

    bool is_idle() const { return phase == IDLE; }

    void begin(uint8_t byte) {
        current_byte = byte;
        phase = START;
        counter = 0;
        bit_index = 0;
    }

    // Returns the pin value for this clock cycle, advances state.
    int tick() {
        switch (phase) {
        case IDLE:
            return 1; // line idle high

        case START:
            if (++counter >= CLKS_PER_BIT) {
                counter = 0;
                phase = DATA;
                bit_index = 0;
            }
            return 0; // start bit low

        case DATA: {
            int pin = (current_byte >> bit_index) & 1;
            if (++counter >= CLKS_PER_BIT) {
                counter = 0;
                bit_index++;
                if (bit_index >= 8) {
                    phase = STOP;
                }
            }
            return pin;
        }

        case STOP:
            if (++counter >= CLKS_PER_BIT) {
                counter = 0;
                phase = IDLE;
            }
            return 1; // stop bit high
        }
        return 1;
    }

private:
    Phase phase;
    int counter;
    int bit_index;
    uint8_t current_byte;
};

// Non-blocking UART TX monitor (uart_tx pin → stdout)

class UartTxMonitor {
public:
    enum Phase { IDLE, START, DATA, STOP };

    UartTxMonitor() : phase(IDLE), counter(0), bit_index(0), byte_acc(0), prev_tx(1) {}

    // Call each clock with the current uart_tx value.
    // Returns decoded byte (0-255) when a full frame is received, -1 otherwise.
    int tick(int tx_pin) {
        int result = -1;

        switch (phase) {
        case IDLE:
            // Detect falling edge (start bit)
            if (prev_tx == 1 && tx_pin == 0) {
                phase = START;
                counter = 1; // already consumed 1 clock of start bit
                byte_acc = 0;
                bit_index = 0;
            }
            break;

        case START:
            counter++;
            // Sample at mid-start-bit
            if (counter >= CLKS_PER_BIT / 2) {
                if (tx_pin != 0) {
                    // False start, back to idle
                    phase = IDLE;
                } else {
                    // Advance to center of first data bit
                    phase = DATA;
                    counter = 0;
                }
            }
            break;

        case DATA:
            counter++;
            if (counter >= CLKS_PER_BIT) {
                // Sample at center of data bit
                if (tx_pin) byte_acc |= (1 << bit_index);
                bit_index++;
                counter = 0;
                if (bit_index >= 8) {
                    phase = STOP;
                }
            }
            break;

        case STOP:
            counter++;
            if (counter >= CLKS_PER_BIT) {
                // Stop bit reached — deliver byte
                result = byte_acc;
                phase = IDLE;
                counter = 0;
            }
            break;
        }

        prev_tx = tx_pin;
        return result;
    }

private:
    Phase phase;
    int counter;
    int bit_index;
    uint8_t byte_acc;
    int prev_tx;
};

// Built-in PDP-8 echo program (CR→CRLF)

static void load_echo_program() {
    // Zero-page constants
    load_word(00020, 07763); // -13 (negated CR for comparison)
    load_word(00021, 00012); // LF character

    // Echo program at 0200
    load_program(00200, {
        06031,  // 0200: KSF         skip if keyboard ready
        05200,  // 0201: JMP 0200    loop
        06036,  // 0202: KRB         read char → AC
        06046,  // 0203: TLS         echo char
        06041,  // 0204: TSF         wait TX done
        05204,  // 0205: JMP 0204
        01020,  // 0206: TAD Z 20    AC += (-13)
        07440,  // 0207: SZA         skip if was CR
        05200,  // 0210: JMP 0200    not CR → next char
        07200,  // 0211: CLA         was CR → send LF
        01021,  // 0212: TAD Z 21    AC = LF
        06046,  // 0213: TLS
        06041,  // 0214: TSF
        05214,  // 0215: JMP 0214
        05200,  // 0216: JMP 0200
    });
}

// Main loop

int main(int argc, char **argv) {
    Verilated::commandArgs(argc, argv);

    dut = new Vpdp8s_top;

    // Load program and reset
    full_reset();
    load_echo_program();
    full_reset();

    // Configure terminal
    setup_terminal();

    const char *banner = "PDP-8/S Interactive Console (Ctrl-C to quit)\r\n";
    write(STDOUT_FILENO, banner, strlen(banner));

    UartRxDriver rx_driver;
    UartTxMonitor tx_monitor;
    std::queue<uint8_t> input_queue;

    static const int POLL_INTERVAL = 1024;
    int poll_counter = 0;

    while (!quit && !dut->dbg_halted) {
        // Feed next byte to RX driver when idle
        if (rx_driver.is_idle() && !input_queue.empty()) {
            rx_driver.begin(input_queue.front());
            input_queue.pop();
        }

        // Drive uart_rx pin
        dut->uart_rx = rx_driver.tick();

        // Clock edge
        tick();

        // Check for TX output
        int byte = tx_monitor.tick(dut->uart_tx);
        if (byte >= 0) {
            uint8_t ch = (uint8_t)byte;
            write(STDOUT_FILENO, &ch, 1);
        }

        // Poll stdin periodically
        if (++poll_counter >= POLL_INTERVAL) {
            poll_counter = 0;
            uint8_t buf[64];
            ssize_t n = read(STDIN_FILENO, buf, sizeof(buf));
            if (n > 0) {
                for (ssize_t i = 0; i < n; i++) {
                    input_queue.push(buf[i]);
                }
            }
        }
    }

    if (dut->dbg_halted) {
        const char *msg = "\r\n[CPU halted]\r\n";
        write(STDOUT_FILENO, msg, strlen(msg));
    }

    delete dut;
    // restore_terminal called by atexit
    return 0;
}
