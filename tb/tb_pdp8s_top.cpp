#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>
#include "Vpdp8s_top.h"
#include "Vpdp8s_top___024root.h"
#include "verilated.h"
#include "verilated_vcd_c.h"

static vluint64_t sim_time = 0;
static Vpdp8s_top *dut;
static VerilatedVcdC *tfp;

static int tests_passed = 0;
static int tests_failed = 0;

static const int CLKS_PER_BIT = 50000000 / 115200; // 434

#define AND_OP  0
#define TAD_OP  1
#define ISZ_OP  2
#define DCA_OP  3
#define JMS_OP  4
#define JMP_OP  5
#define IOT_OP  6
#define OPR_OP  7

static int mri(int op, int ind, int page, int offset) {
    return (op << 9) | (ind ? (1 << 8) : 0) | (page ? (1 << 7) : 0) | (offset & 0x7F);
}

static int opr1(int cla, int cll, int cma, int cml, int rar, int ral, int bsw_or_twice, int iac) {
    int inst = 07000;
    if (cla) inst |= 0200;
    if (cll) inst |= 0100;
    if (cma) inst |= 0040;
    if (cml) inst |= 0020;
    if (rar) inst |= 0010;
    if (ral) inst |= 0004;
    if (bsw_or_twice) inst |= 0002;
    if (iac) inst |= 0001;
    return inst;
}

static int opr2(int cla, int sma, int sza, int snl, int reverse, int osr, int hlt) {
    int inst = 07400;
    if (cla) inst |= 0200;
    if (sma) inst |= 0100;
    if (sza) inst |= 0040;
    if (snl) inst |= 0020;
    if (reverse) inst |= 0010;
    if (osr) inst |= 0004;
    if (hlt) inst |= 0002;
    return inst;
}

static void tick() {
    dut->clk = 0;
    dut->eval();
    if (tfp) tfp->dump(sim_time++);
    dut->clk = 1;
    dut->eval();
    if (tfp) tfp->dump(sim_time++);
}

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
    dut->uart_rx = 1;  // idle high
    dut->sr = 0;
    for (int i = 0; i < 10; i++) tick();
    dut->rst_n = 1;
    tick();
}

static int run_until_halt(int max_cycles = 500000) {
    int cycles = 0;
    while (!dut->dbg_halted && cycles < max_cycles) {
        tick();
        cycles++;
    }
    return cycles;
}

// UART helpers

// Bit-bang one byte on uart_rx (start + 8 data LSB-first + stop)
static void send_uart_byte(uint8_t byte) {
    // Start bit
    dut->uart_rx = 0;
    for (int i = 0; i < CLKS_PER_BIT; i++) tick();

    // 8 data bits, LSB first
    for (int bit = 0; bit < 8; bit++) {
        dut->uart_rx = (byte >> bit) & 1;
        for (int i = 0; i < CLKS_PER_BIT; i++) tick();
    }

    // Stop bit
    dut->uart_rx = 1;
    for (int i = 0; i < CLKS_PER_BIT; i++) tick();
}

// Monitor uart_tx and decode one 8N1 frame.
// Returns the decoded byte, or -1 on timeout.
static int receive_uart_byte(int timeout_cycles = 500000) {
    // Wait for start bit (falling edge on uart_tx)
    int waited = 0;
    while (dut->uart_tx != 0) {
        tick();
        waited++;
        if (waited >= timeout_cycles) return -1;
    }

    // We're at the beginning of the start bit.
    // Advance to mid-bit to sample reliably.
    for (int i = 0; i < CLKS_PER_BIT / 2; i++) tick();

    // Verify start bit is still low
    if (dut->uart_tx != 0) return -1;

    // Advance to center of first data bit
    for (int i = 0; i < CLKS_PER_BIT; i++) tick();

    // Sample 8 data bits
    uint8_t byte = 0;
    for (int bit = 0; bit < 8; bit++) {
        if (dut->uart_tx) byte |= (1 << bit);
        if (bit < 7) {
            for (int i = 0; i < CLKS_PER_BIT; i++) tick();
        }
    }

    // Advance through stop bit
    for (int i = 0; i < CLKS_PER_BIT; i++) tick();

    return byte;
}

// Test 1: TX single char
// PDP-8 program: TAD 'A'; TLS; HLT
// Verify uart_tx serial stream decodes to 0x41.
static void test_tx_single_char() {
    printf("\n=== Test 1: TX Single Char ===\n");
    full_reset();

    load_word(00020, 00101);  // 'A' = 0x41 = 0101 octal
    load_program(00200, {
        opr1(1, 1, 0, 0, 0, 0, 0, 0),  // CLA CLL
        mri(TAD_OP, 0, 0, 020),          // TAD Z 20 -> AC = 'A'
        06046,                            // TLS (TCF + TPC)
        opr2(0, 0, 0, 0, 0, 0, 1),      // HLT
    });
    full_reset();

    // Run CPU until it sends the TLS, then decode the UART frame.
    // The CPU will halt quickly, but uart_tx serialization takes ~4340 clocks.
    int byte = receive_uart_byte();

    if (byte == 0x41) {
        printf("  PASS TX single char: received 'A' (0x%02x)\n", byte);
        tests_passed++;
    } else {
        printf("  FAIL TX single char: expected 0x41, got 0x%02x\n", byte);
        tests_failed++;
    }
}

// Test 2: TX multi-char with flow control
// Program outputs "Hi" using TSF/JMP/TLS loop.
// Verify both characters decoded correctly from uart_tx.
static void test_tx_multi_char() {
    printf("\n=== Test 2: TX Multi-Char with Flow Control ===\n");
    full_reset();

    // Store 'H' and 'i' in zero page
    load_word(00020, 00110);  // 'H' = 0x48 = 0110 octal
    load_word(00021, 00151);  // 'i' = 0x69 = 0151 octal

    // Program:
    // 0200: CLA CLL
    // 0201: TAD Z 20       / load 'H'
    // 0202: TLS             / print 'H'
    // 0203: TSF             / wait for TX done
    // 0204: JMP 0203        / spin
    // 0205: CLA CLL
    // 0206: TAD Z 21       / load 'i'
    // 0207: TLS             / print 'i'
    // 0210: HLT
    load_program(00200, {
        opr1(1, 1, 0, 0, 0, 0, 0, 0),  // CLA CLL
        mri(TAD_OP, 0, 0, 020),          // TAD Z 20
        06046,                            // TLS
        06041,                            // TSF
        mri(JMP_OP, 0, 1, 003),          // JMP 0203
        opr1(1, 1, 0, 0, 0, 0, 0, 0),  // CLA CLL
        mri(TAD_OP, 0, 0, 021),          // TAD Z 21
        06046,                            // TLS
        opr2(0, 0, 0, 0, 0, 0, 1),      // HLT
    });
    full_reset();

    int ch1 = receive_uart_byte();
    int ch2 = receive_uart_byte();

    bool pass = true;
    if (ch1 == 'H') {
        printf("  PASS TX char 1: received 'H' (0x%02x)\n", ch1);
        tests_passed++;
    } else {
        printf("  FAIL TX char 1: expected 'H' (0x48), got 0x%02x\n", ch1);
        tests_failed++;
        pass = false;
    }

    if (ch2 == 'i') {
        printf("  PASS TX char 2: received 'i' (0x%02x)\n", ch2);
        tests_passed++;
    } else {
        printf("  FAIL TX char 2: expected 'i' (0x69), got 0x%02x\n", ch2);
        tests_failed++;
        pass = false;
    }
}

// Test 3: RX single char
// Program: KSF; JMP .-1; KRB; HLT
// Bit-bang 'X' on uart_rx. Verify AC == 0x58 after halt.
static void test_rx_single_char() {
    printf("\n=== Test 3: RX Single Char ===\n");
    full_reset();

    // KSF; JMP .-1; KRB; HLT
    load_program(00200, {
        06031,                            // KSF
        mri(JMP_OP, 0, 1, 000),          // JMP 0200
        06036,                            // KRB
        opr2(0, 0, 0, 0, 0, 0, 1),      // HLT
    });
    full_reset();

    // Let CPU spin a bit on KSF loop
    for (int i = 0; i < 100; i++) tick();

    // Bit-bang 'X' (0x58) on uart_rx
    send_uart_byte(0x58);

    // Now run until halt — CPU should see kbd_data_valid go high
    run_until_halt(50000);

    int ac = dut->dbg_ac & 0xFFF;
    if (ac == 0x58) {
        printf("  PASS RX single char: AC = 0x%02x ('X')\n", ac);
        tests_passed++;
    } else {
        printf("  FAIL RX single char: expected AC=0x58, got 0x%03x\n", ac);
        tests_failed++;
    }
}

// Test 4: Loopback echo
// Program reads a char (KRB) and echoes it (TLS), then halts.
// Send 'Z' on uart_rx, verify 'Z' comes back on uart_tx.
static void test_loopback_echo() {
    printf("\n=== Test 4: Loopback Echo ===\n");
    full_reset();

    // Program:
    // 0200: KSF
    // 0201: JMP 0200
    // 0202: KRB          / read char into AC
    // 0203: TLS           / echo it out
    // 0204: HLT
    load_program(00200, {
        06031,                            // KSF
        mri(JMP_OP, 0, 1, 000),          // JMP 0200
        06036,                            // KRB
        06046,                            // TLS
        opr2(0, 0, 0, 0, 0, 0, 1),      // HLT
    });
    full_reset();

    // Let CPU start spinning on KSF
    for (int i = 0; i < 100; i++) tick();

    // Bit-bang 'Z' (0x5A) on uart_rx
    send_uart_byte(0x5A);

    // CPU will read the char, then echo it via TLS.
    // Now receive the echoed char from uart_tx.
    int echoed = receive_uart_byte();

    if (echoed == 'Z') {
        printf("  PASS Loopback echo: received 'Z' (0x%02x)\n", echoed);
        tests_passed++;
    } else {
        printf("  FAIL Loopback echo: expected 'Z' (0x5A), got 0x%02x\n", echoed);
        tests_failed++;
    }
}

// Main
int main(int argc, char **argv) {
    Verilated::commandArgs(argc, argv);
    Verilated::traceEverOn(true);

    dut = new Vpdp8s_top;
    tfp = new VerilatedVcdC;
    dut->trace(tfp, 99);
    tfp->open("trace_top.vcd");

    printf("PDP-8/S + UART Bridge — Test Suite\n");
    printf("==================================\n");

    test_tx_single_char();
    test_tx_multi_char();
    test_rx_single_char();
    test_loopback_echo();

    printf("\n==================================\n");
    printf("Results: %d PASSED, %d FAILED\n", tests_passed, tests_failed);
    printf("==================================\n");

    tfp->close();
    delete tfp;
    delete dut;

    return tests_failed > 0 ? 1 : 0;
}
