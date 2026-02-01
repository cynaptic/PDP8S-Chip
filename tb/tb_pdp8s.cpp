#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>
#include "Vpdp8s.h"
#include "Vpdp8s___024root.h"
#include "verilated.h"
#include "verilated_vcd_c.h"

static vluint64_t sim_time = 0;
static Vpdp8s *dut;
static VerilatedVcdC *tfp;

static int tests_passed = 0;
static int tests_failed = 0;

#define AND_OP  0  // 0xxx
#define TAD_OP  1  // 1xxx
#define ISZ_OP  2  // 2xxx
#define DCA_OP  3  // 3xxx
#define JMS_OP  4  // 4xxx
#define JMP_OP  5  // 5xxx
#define IOT_OP  6  // 6xxx
#define OPR_OP  7  // 7xxx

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

static void reset() {
    dut->rst_n = 0;
    dut->mem_load_en = 0;
    dut->tty_ready = 1;
    dut->kbd_data_valid = 0;
    dut->kbd_data = 0;
    dut->sr = 0;
    for (int i = 0; i < 10; i++) tick();
    dut->rst_n = 1;
    tick();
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
    dut->tty_ready = 1;
    dut->kbd_data_valid = 0;
    dut->kbd_data = 0;
    dut->sr = 0;
    for (int i = 0; i < 10; i++) tick();
    dut->rst_n = 1;
    tick();
}

// Run until halted or max cycles
static int run_until_halt(int max_cycles = 50000) {
    int cycles = 0;
    while (!dut->dbg_halted && cycles < max_cycles) {
        tick();
        cycles++;
    }
    return cycles;
}

static bool check_ac(int expected, const char *test_name) {
    int actual = dut->dbg_ac & 0xFFF;
    expected &= 0xFFF;
    if (actual != expected) {
        printf("  FAIL %s: AC expected %04o, got %04o\n", test_name, expected, actual);
        tests_failed++;
        return false;
    }
    printf("  PASS %s: AC = %04o\n", test_name, actual);
    tests_passed++;
    return true;
}

static bool check_link(int expected, const char *test_name) {
    int actual = dut->dbg_link;
    if (actual != expected) {
        printf("  FAIL %s: LINK expected %d, got %d\n", test_name, expected, actual);
        tests_failed++;
        return false;
    }
    printf("  PASS %s: LINK = %d\n", test_name, actual);
    tests_passed++;
    return true;
}

static bool check_pc(int expected, const char *test_name) {
    int actual = dut->dbg_pc & 0xFFF;
    expected &= 0xFFF;
    if (actual != expected) {
        printf("  FAIL %s: PC expected %04o, got %04o\n", test_name, expected, actual);
        tests_failed++;
        return false;
    }
    printf("  PASS %s: PC = %04o\n", test_name, actual);
    tests_passed++;
    return true;
}

static bool check_halted(bool expected, const char *test_name) {
    bool actual = dut->dbg_halted;
    if (actual != expected) {
        printf("  FAIL %s: HALTED expected %d, got %d\n", test_name, expected ? 1 : 0, actual ? 1 : 0);
        tests_failed++;
        return false;
    }
    printf("  PASS %s: HALTED = %d\n", test_name, actual ? 1 : 0);
    tests_passed++;
    return true;
}

static int read_mem(int addr) {
    return dut->rootp->pdp8s__DOT__mem[addr] & 0xFFF;
}

static bool check_mem(int addr, int expected, const char *test_name) {
    int actual = read_mem(addr);
    expected &= 0xFFF;
    if (actual != expected) {
        printf("  FAIL %s: mem[%04o] expected %04o, got %04o\n", test_name, addr, expected, actual);
        tests_failed++;
        return false;
    }
    printf("  PASS %s: mem[%04o] = %04o\n", test_name, addr, actual);
    tests_passed++;
    return true;
}

// Test 1: AND instruction
static void test_and() {
    printf("\n=== Test 1: AND ===\n");
    full_reset();

    // Program at 0200:
    //   CLA CLL      / clear AC and link
    //   TAD Z 20     / AC = mem[0020] = 0377
    //   AND Z 21     / AC = AC & mem[0021] = 0377 & 0707 = 0307
    //   HLT
    load_word(00020, 00377);
    load_word(00021, 00707);
    load_program(00200, {
        opr1(1, 1, 0, 0, 0, 0, 0, 0),  // CLA CLL
        mri(TAD_OP, 0, 0, 020),          // TAD Z 20
        mri(AND_OP, 0, 0, 021),          // AND Z 21
        opr2(0, 0, 0, 0, 0, 0, 1),      // HLT
    });
    full_reset();
    run_until_halt();
    check_ac(00307, "AND result");
}

// Test 2: TAD instruction
static void test_tad() {
    printf("\n=== Test 2: TAD ===\n");

    full_reset();
    load_word(00020, 00005);
    load_word(00021, 00003);
    load_program(00200, {
        opr1(1, 1, 0, 0, 0, 0, 0, 0),  // CLA CLL
        mri(TAD_OP, 0, 0, 020),          // TAD Z 20 -> AC=5
        mri(TAD_OP, 0, 0, 021),          // TAD Z 21 -> AC=8
        opr2(0, 0, 0, 0, 0, 0, 1),      // HLT
    });
    full_reset();
    run_until_halt();
    check_ac(00010, "TAD basic add");
    check_link(0, "TAD no overflow");

    // Overflow test: 4000 + 4000 = 0, link toggles
    full_reset();
    load_word(00020, 04000);
    load_word(00021, 04000);
    load_program(00200, {
        opr1(1, 1, 0, 0, 0, 0, 0, 0),  // CLA CLL
        mri(TAD_OP, 0, 0, 020),          // TAD Z 20 -> AC=4000
        mri(TAD_OP, 0, 0, 021),          // TAD Z 21 -> AC=0, L=1
        opr2(0, 0, 0, 0, 0, 0, 1),      // HLT
    });
    full_reset();
    run_until_halt();
    check_ac(00000, "TAD overflow AC");
    check_link(1, "TAD overflow link");
}

// Test 3: ISZ instruction
static void test_isz() {
    printf("\n=== Test 3: ISZ ===\n");

    // ISZ non-skip (counter not zero after increment)
    full_reset();
    load_word(00020, 00005);  // Will become 6, no skip
    load_program(00200, {
        opr1(1, 1, 0, 0, 0, 0, 0, 0),  // CLA CLL
        mri(ISZ_OP, 0, 0, 020),          // ISZ Z 20 -> mem[20]=6, no skip
        opr2(0, 0, 0, 0, 0, 0, 1),      // HLT (reached if no skip)
        opr1(1, 0, 0, 0, 0, 0, 0, 1),  // CLA IAC (skipped to if skip)
        opr2(0, 0, 0, 0, 0, 0, 1),      // HLT
    });
    full_reset();
    run_until_halt();
    check_ac(00000, "ISZ no-skip AC unchanged");
    check_mem(00020, 00006, "ISZ incremented value");

    // ISZ skip (counter = 7777 -> wraps to 0)
    full_reset();
    load_word(00020, 07777);  // -1, will become 0 -> skip
    load_program(00200, {
        opr1(1, 1, 0, 0, 0, 0, 0, 0),  // CLA CLL
        mri(ISZ_OP, 0, 0, 020),          // ISZ Z 20 -> mem[20]=0, skip
        mri(TAD_OP, 0, 0, 020),          // TAD (skipped)
        opr2(0, 0, 0, 0, 0, 0, 1),      // HLT
    });
    full_reset();
    run_until_halt();
    check_ac(00000, "ISZ skip AC");
    check_mem(00020, 00000, "ISZ wrapped to zero");
}

// Test 4: DCA instruction
static void test_dca() {
    printf("\n=== Test 4: DCA ===\n");
    full_reset();
    load_word(00020, 00000);
    load_program(00200, {
        opr1(1, 1, 0, 0, 0, 0, 0, 0),  // CLA CLL
        mri(TAD_OP, 0, 0, 020),          // TAD to load a value... let's use IAC
        opr1(1, 0, 0, 0, 0, 0, 0, 0),  // CLA
    });
    // Simpler: load a constant, DCA it, check
    full_reset();
    load_word(00020, 00123);
    load_program(00200, {
        opr1(1, 1, 0, 0, 0, 0, 0, 0),  // CLA CLL
        mri(TAD_OP, 0, 0, 020),          // TAD Z 20 -> AC=0123
        mri(DCA_OP, 0, 0, 021),          // DCA Z 21 -> mem[21]=0123, AC=0
        opr2(0, 0, 0, 0, 0, 0, 1),      // HLT
    });
    full_reset();
    run_until_halt();
    check_ac(00000, "DCA AC cleared");
    check_mem(00021, 00123, "DCA stored value");
}

// Test 5: JMS instruction
static void test_jms() {
    printf("\n=== Test 5: JMS ===\n");
    full_reset();
    // Program at 0200:
    //   JMS 0210     / call subroutine at 0210
    //   HLT          / return here (0201), then halt
    // At 0210:
    //   0000         / return address stored here by JMS
    //   CLA IAC      / AC = 1 (at 0211)
    //   JMP I 0210   / return via indirect jump through 0210
    load_word(00210, 0);
    load_program(00200, {
        mri(JMS_OP, 0, 1, 010),          // JMS 0210 (current page, offset 010)
        opr2(0, 0, 0, 0, 0, 0, 1),      // HLT (at 0201)
    });
    load_program(00211, {
        opr1(1, 0, 0, 0, 0, 0, 0, 1),  // CLA IAC -> AC=1
        mri(JMP_OP, 1, 1, 010),          // JMP I 0210 (indirect, current page)
    });
    full_reset();
    run_until_halt();
    check_ac(00001, "JMS subroutine set AC");
    check_mem(00210, 00201, "JMS stored return address");
}

// Test 6: JMP instruction
static void test_jmp() {
    printf("\n=== Test 6: JMP ===\n");
    full_reset();
    // JMP to 0210, which has HLT
    load_program(00200, {
        mri(JMP_OP, 0, 1, 010),          // JMP 0210
    });
    load_program(00210, {
        opr2(0, 0, 0, 0, 0, 0, 1),      // HLT
    });
    full_reset();
    run_until_halt();
    check_halted(true, "JMP halted at target");
}

// Test 7: OPR Group 1 instructions
static void test_opr1() {
    printf("\n=== Test 7: OPR Group 1 ===\n");

    // CLA
    full_reset();
    load_word(00020, 00077);
    load_program(00200, {
        mri(TAD_OP, 0, 0, 020),          // TAD Z 20 -> AC=077
        opr1(1, 0, 0, 0, 0, 0, 0, 0),  // CLA -> AC=0
        opr2(0, 0, 0, 0, 0, 0, 1),      // HLT
    });
    full_reset();
    run_until_halt();
    check_ac(00000, "CLA");

    // CLL
    full_reset();
    load_word(00020, 04000);
    load_word(00021, 04000);
    load_program(00200, {
        opr1(1, 1, 0, 0, 0, 0, 0, 0),  // CLA CLL
        mri(TAD_OP, 0, 0, 020),          // TAD -> AC=4000
        mri(TAD_OP, 0, 0, 021),          // TAD -> AC=0, L=1
        opr1(0, 1, 0, 0, 0, 0, 0, 0),  // CLL -> L=0
        opr2(0, 0, 0, 0, 0, 0, 1),      // HLT
    });
    full_reset();
    run_until_halt();
    check_link(0, "CLL");

    // CMA
    full_reset();
    load_program(00200, {
        opr1(1, 1, 0, 0, 0, 0, 0, 0),  // CLA CLL
        opr1(0, 0, 1, 0, 0, 0, 0, 0),  // CMA -> AC=7777
        opr2(0, 0, 0, 0, 0, 0, 1),      // HLT
    });
    full_reset();
    run_until_halt();
    check_ac(07777, "CMA");

    // CML
    full_reset();
    load_program(00200, {
        opr1(1, 1, 0, 0, 0, 0, 0, 0),  // CLA CLL
        opr1(0, 0, 0, 1, 0, 0, 0, 0),  // CML -> L=1
        opr2(0, 0, 0, 0, 0, 0, 1),      // HLT
    });
    full_reset();
    run_until_halt();
    check_link(1, "CML");

    // IAC
    full_reset();
    load_program(00200, {
        opr1(1, 1, 0, 0, 0, 0, 0, 0),  // CLA CLL
        opr1(0, 0, 0, 0, 0, 0, 0, 1),  // IAC -> AC=1
        opr2(0, 0, 0, 0, 0, 0, 1),      // HLT
    });
    full_reset();
    run_until_halt();
    check_ac(00001, "IAC");

    // RAR
    full_reset();
    load_word(00020, 00002);
    load_program(00200, {
        opr1(1, 1, 0, 0, 0, 0, 0, 0),  // CLA CLL
        mri(TAD_OP, 0, 0, 020),          // TAD Z 20 -> AC=0002
        opr1(0, 0, 0, 0, 1, 0, 0, 0),  // RAR -> AC=0001, L=0
        opr2(0, 0, 0, 0, 0, 0, 1),      // HLT
    });
    full_reset();
    run_until_halt();
    check_ac(00001, "RAR");
    check_link(0, "RAR link");

    // RAL
    full_reset();
    load_word(00020, 00002);
    load_program(00200, {
        opr1(1, 1, 0, 0, 0, 0, 0, 0),  // CLA CLL
        mri(TAD_OP, 0, 0, 020),          // TAD Z 20 -> AC=0002
        opr1(0, 0, 0, 0, 0, 1, 0, 0),  // RAL -> AC=0004, L=0
        opr2(0, 0, 0, 0, 0, 0, 1),      // HLT
    });
    full_reset();
    run_until_halt();
    check_ac(00004, "RAL");
    check_link(0, "RAL link");

    // RTR (rotate right twice)
    full_reset();
    load_word(00020, 00004);
    load_program(00200, {
        opr1(1, 1, 0, 0, 0, 0, 0, 0),  // CLA CLL
        mri(TAD_OP, 0, 0, 020),          // TAD Z 20 -> AC=0004
        opr1(0, 0, 0, 0, 1, 0, 1, 0),  // RTR -> AC=0001, L=0
        opr2(0, 0, 0, 0, 0, 0, 1),      // HLT
    });
    full_reset();
    run_until_halt();
    check_ac(00001, "RTR");
    check_link(0, "RTR link");

    // RTL (rotate left twice)
    full_reset();
    load_word(00020, 00002);
    load_program(00200, {
        opr1(1, 1, 0, 0, 0, 0, 0, 0),  // CLA CLL
        mri(TAD_OP, 0, 0, 020),          // TAD Z 20 -> AC=0002
        opr1(0, 0, 0, 0, 0, 1, 1, 0),  // RTL -> AC=0010, L=0
        opr2(0, 0, 0, 0, 0, 0, 1),      // HLT
    });
    full_reset();
    run_until_halt();
    check_ac(00010, "RTL");
    check_link(0, "RTL link");

    // Combination: CLA CLL CMA CML IAC RAL = 7
    // CLA -> AC=0; CLL -> L=0; CMA -> AC=7777; CML -> L=1;
    // IAC -> AC=0000, L toggles -> L=0; RAL -> AC=0000, L=0
    // Actually: CMA -> 7777, CML -> L=1, IAC -> 7777+1=0000 carry=1, L=1^1=0
    // RAL -> {AC[10:0], L} = {000_0000_0000, 0} = 0000, L=AC[11]=0
    full_reset();
    load_program(00200, {
        opr1(1, 1, 1, 1, 0, 1, 0, 1),  // CLA CLL CMA CML IAC RAL
        opr2(0, 0, 0, 0, 0, 0, 1),      // HLT
    });
    full_reset();
    run_until_halt();
    check_ac(00000, "CLA CLL CMA CML IAC RAL = AC");
    check_link(0, "CLA CLL CMA CML IAC RAL = link");
}

// Test 8: OPR Group 2 instructions
static void test_opr2() {
    printf("\n=== Test 8: OPR Group 2 ===\n");

    // SMA - skip if AC negative (AC[11]=1)
    // Case: AC is negative -> skip
    full_reset();
    load_word(00020, 04000);  // -2048
    load_program(00200, {
        opr1(1, 1, 0, 0, 0, 0, 0, 0),  // CLA CLL
        mri(TAD_OP, 0, 0, 020),          // TAD Z 20 -> AC=4000 (negative)
        opr2(0, 1, 0, 0, 0, 0, 0),      // SMA -> skip (AC is negative)
        opr1(1, 0, 0, 0, 0, 0, 0, 0),  // CLA (skipped)
        opr2(0, 0, 0, 0, 0, 0, 1),      // HLT
    });
    full_reset();
    run_until_halt();
    check_ac(04000, "SMA skip taken");

    // SMA - AC is positive -> no skip
    full_reset();
    load_word(00020, 00001);
    load_program(00200, {
        opr1(1, 1, 0, 0, 0, 0, 0, 0),  // CLA CLL
        mri(TAD_OP, 0, 0, 020),          // TAD Z 20 -> AC=1 (positive)
        opr2(0, 1, 0, 0, 0, 0, 0),      // SMA -> no skip
        opr1(1, 0, 0, 0, 0, 0, 0, 0),  // CLA -> AC=0
        opr2(0, 0, 0, 0, 0, 0, 1),      // HLT
    });
    full_reset();
    run_until_halt();
    check_ac(00000, "SMA no skip");

    // SZA - skip if AC zero
    full_reset();
    load_program(00200, {
        opr1(1, 1, 0, 0, 0, 0, 0, 0),  // CLA CLL -> AC=0
        opr2(0, 0, 1, 0, 0, 0, 0),      // SZA -> skip (AC=0)
        opr1(0, 0, 0, 0, 0, 0, 0, 1),  // IAC (skipped)
        opr2(0, 0, 0, 0, 0, 0, 1),      // HLT
    });
    full_reset();
    run_until_halt();
    check_ac(00000, "SZA skip taken");

    // SNL - skip if link set
    full_reset();
    load_program(00200, {
        opr1(1, 1, 0, 0, 0, 0, 0, 0),  // CLA CLL
        opr1(0, 0, 0, 1, 0, 0, 0, 0),  // CML -> L=1
        opr2(0, 0, 0, 1, 0, 0, 0),      // SNL -> skip (L=1)
        opr1(0, 1, 0, 0, 0, 0, 0, 0),  // CLL (skipped)
        opr2(0, 0, 0, 0, 0, 0, 1),      // HLT
    });
    full_reset();
    run_until_halt();
    check_link(1, "SNL skip taken");

    // AND group: SPA (skip if positive) - reverse=1, sma=1
    full_reset();
    load_word(00020, 00001);
    load_program(00200, {
        opr1(1, 1, 0, 0, 0, 0, 0, 0),  // CLA CLL
        mri(TAD_OP, 0, 0, 020),          // TAD Z 20 -> AC=1 (positive)
        opr2(0, 1, 0, 0, 1, 0, 0),      // SPA -> skip (AC positive)
        opr1(1, 0, 0, 0, 0, 0, 0, 0),  // CLA (skipped)
        opr2(0, 0, 0, 0, 0, 0, 1),      // HLT
    });
    full_reset();
    run_until_halt();
    check_ac(00001, "SPA skip taken");

    // CLA in Group 2
    full_reset();
    load_word(00020, 00077);
    load_program(00200, {
        mri(TAD_OP, 0, 0, 020),          // TAD Z 20 -> AC=077
        opr2(1, 0, 0, 0, 0, 0, 0),      // CLA -> AC=0
        opr2(0, 0, 0, 0, 0, 0, 1),      // HLT
    });
    full_reset();
    run_until_halt();
    check_ac(00000, "Group 2 CLA");

    // OSR
    full_reset();
    load_program(00200, {
        opr1(1, 1, 0, 0, 0, 0, 0, 0),  // CLA CLL
        opr2(0, 0, 0, 0, 0, 1, 0),      // OSR -> AC = AC | SR
        opr2(0, 0, 0, 0, 0, 0, 1),      // HLT
    });
    dut->sr = 00052;
    full_reset();
    dut->sr = 00052;
    run_until_halt();
    check_ac(00052, "OSR");

    // HLT
    full_reset();
    load_program(00200, {
        opr2(0, 0, 0, 0, 0, 0, 1),      // HLT
    });
    full_reset();
    run_until_halt();
    check_halted(true, "HLT");
}

// Test 9: Indirect addressing
static void test_indirect() {
    printf("\n=== Test 9: Indirect Addressing ===\n");

    // Page zero indirect: TAD I Z 20, where mem[20]=0030, mem[30]=0123
    full_reset();
    load_word(00020, 00030);  // Pointer -> 0030
    load_word(00030, 00123);  // Value at 0030
    load_program(00200, {
        opr1(1, 1, 0, 0, 0, 0, 0, 0),  // CLA CLL
        mri(TAD_OP, 1, 0, 020),          // TAD I Z 20 -> indirect through mem[20]=030, AC=mem[030]=0123
        opr2(0, 0, 0, 0, 0, 0, 1),      // HLT
    });
    full_reset();
    run_until_halt();
    check_ac(00123, "Indirect TAD");

    // Current page indirect
    full_reset();
    load_word(00220, 00030);  // Pointer at 0220 -> 0030
    load_word(00030, 00456);  // Value
    load_program(00200, {
        opr1(1, 1, 0, 0, 0, 0, 0, 0),  // CLA CLL
        mri(TAD_OP, 1, 1, 020),          // TAD I 220 (current page, offset 020, indirect)
        opr2(0, 0, 0, 0, 0, 0, 1),      // HLT
    });
    full_reset();
    run_until_halt();
    check_ac(00456, "Indirect current page TAD");
}

// Test 10: Auto-increment
static void test_autoincrement() {
    printf("\n=== Test 10: Auto-Increment ===\n");

    // Use auto-increment location 0010
    // mem[0010] = 0050 (pointer)
    // mem[0051] = 0777 (value - note pointer gets incremented first!)
    // TAD I Z 10 -> mem[10] becomes 0051, then fetches mem[0051]
    full_reset();
    load_word(00010, 00050);  // Auto-incr pointer
    load_word(00051, 00777);  // Value at incremented address
    load_program(00200, {
        opr1(1, 1, 0, 0, 0, 0, 0, 0),  // CLA CLL
        mri(TAD_OP, 1, 0, 010),          // TAD I Z 10 -> auto-incr 10 to 51, AC=mem[51]=0777
        opr2(0, 0, 0, 0, 0, 0, 1),      // HLT
    });
    full_reset();
    run_until_halt();
    check_ac(00777, "Auto-increment TAD value");
    check_mem(00010, 00051, "Auto-increment pointer updated");
}

// Test 11: Current page addressing
static void test_current_page() {
    printf("\n=== Test 11: Current Page Addressing ===\n");

    // Load value at current page address 0230
    full_reset();
    load_word(00230, 00555);
    load_program(00200, {
        opr1(1, 1, 0, 0, 0, 0, 0, 0),  // CLA CLL
        mri(TAD_OP, 0, 1, 030),          // TAD 0230 (current page, offset 030)
        opr2(0, 0, 0, 0, 0, 0, 1),      // HLT
    });
    full_reset();
    run_until_halt();
    check_ac(00555, "Current page TAD");
}

// Test 12: TTY output (IOT device 04)
static void test_tty() {
    printf("\n=== Test 12: TTY Output ===\n");
    full_reset();

    // Program: load 'A' (0101), TLS (clear flag + print), HLT
    load_word(00020, 00101);  // 'A' = 0x41 = 0101 octal
    load_program(00200, {
        opr1(1, 1, 0, 0, 0, 0, 0, 0),  // CLA CLL
        mri(TAD_OP, 0, 0, 020),          // TAD Z 20 -> AC = 'A'
        06046,                            // TLS (TCF + TPC)
        opr2(0, 0, 0, 0, 0, 0, 1),      // HLT
    });
    full_reset();
    dut->tty_ready = 1;

    // Run and capture TTY output
    int got_char = -1;
    int cycles = 0;
    while (!dut->dbg_halted && cycles < 10000) {
        tick();
        if (dut->tty_data_valid) {
            got_char = dut->tty_data;
        }
        cycles++;
    }

    if (got_char == 0x41) {
        printf("  PASS TTY output char: 'A' (0x%02x)\n", got_char);
        tests_passed++;
    } else {
        printf("  FAIL TTY output char: expected 0x41, got 0x%02x\n", got_char);
        tests_failed++;
    }

    // TSF test: skip if ready
    full_reset();
    load_program(00200, {
        opr1(1, 1, 0, 0, 0, 0, 0, 0),  // CLA CLL
        06041,                            // TSF -> skip if tty_ready
        opr1(0, 0, 0, 0, 0, 0, 0, 1),  // IAC (skipped if ready)
        opr2(0, 0, 0, 0, 0, 0, 1),      // HLT
    });
    full_reset();
    dut->tty_ready = 1;
    // Give a couple cycles for tty_flag to sync
    tick(); tick();
    run_until_halt();
    check_ac(00000, "TSF skip when ready");
}

// Test 13: KBD input (IOT device 03)
static void test_kbd() {
    printf("\n=== Test 13: KBD Input ===\n");
    full_reset();

    // Program: wait for keyboard, read char, halt
    // KSF; JMP .-1; KRB; HLT
    load_program(00200, {
        06031,                            // KSF -> skip if kbd flag
        mri(JMP_OP, 0, 1, 000),          // JMP 0200 (loop back)
        06036,                            // KRB (KCC+KRS: clear AC, read char, clear flag)
        opr2(0, 0, 0, 0, 0, 0, 1),      // HLT
    });
    full_reset();

    // Run a few cycles without input
    for (int i = 0; i < 200; i++) tick();

    // Inject character 'X' (0x58)
    dut->kbd_data = 0x58;
    dut->kbd_data_valid = 1;
    tick();
    tick();
    dut->kbd_data_valid = 0;

    // Run until halt
    run_until_halt(10000);
    check_ac(00130, "KBD read char 'X' (octal 130)");
}

// Test 14: Composite program (counting loop)
static void test_counting_loop() {
    printf("\n=== Test 14: Counting Loop ===\n");
    full_reset();

    // Count from -5 to 0 using ISZ
    // Location 20: counter (-5 = 7773 octal)
    // Location 21: result accumulator (0)
    // Program:
    //   0200: ISZ Z 20     / increment counter
    //   0201: JMP 0203     / not zero yet, skip HLT
    //   0202: HLT          / done (counter reached 0) -- wait, ISZ skip means "skip if zero"
    // Correct logic:
    //   0200: CLA CLL
    //   0201: ISZ Z 20     / increment counter, skip if zero
    //   0202: JMP 0201     / loop back (not zero yet)
    //   0203: TAD Z 21     / load result
    //   0204: HLT
    // But we want to accumulate something. Let's count iterations.
    //   mem[20] = -5 (7773)
    //   mem[21] = 0
    //   0200: CLA CLL
    //   0201: TAD Z 21   / AC = result
    //   0202: IAC         / AC += 1
    //   0203: DCA Z 21   / store back
    //   0204: ISZ Z 20   / increment counter, skip if zero
    //   0205: JMP 0201   / loop
    //   0206: TAD Z 21   / load final result
    //   0207: HLT
    load_word(00020, 07773);  // -5
    load_word(00021, 00000);  // result = 0
    load_program(00200, {
        opr1(1, 1, 0, 0, 0, 0, 0, 0),  // 0200: CLA CLL
        mri(TAD_OP, 0, 0, 021),          // 0201: TAD Z 21
        opr1(0, 0, 0, 0, 0, 0, 0, 1),  // 0202: IAC
        mri(DCA_OP, 0, 0, 021),          // 0203: DCA Z 21
        mri(ISZ_OP, 0, 0, 020),          // 0204: ISZ Z 20
        mri(JMP_OP, 0, 1, 001),          // 0205: JMP 0201
        mri(TAD_OP, 0, 0, 021),          // 0206: TAD Z 21
        opr2(0, 0, 0, 0, 0, 0, 1),      // 0207: HLT
    });
    full_reset();
    run_until_halt();
    check_ac(00005, "Counting loop result (5 iterations)");
}

// Test 15: Hello World program
static void test_hello_world() {
    printf("\n=== Test 15: Hello World ===\n");
    full_reset();

    const char *hello = "HELLO\r\n";
    int hello_len = strlen(hello);

    // String stored at 0030-003F
    for (int i = 0; i < hello_len; i++) {
        load_word(00030 + i, hello[i] & 0xFF);
    }
    load_word(00030 + hello_len, 0);  // null terminator

    // Pointer at 0020
    load_word(00020, 00027);  // Points to 0027, auto-incr will make it 0030 first time

    load_word(00010, 00027);  // Will be incremented to 0030 on first access

    // Counter at 0021 = -(length)
    load_word(00021, (-hello_len) & 0xFFF);

    // 0200: CLA CLL
    // 0201: TAD I Z 10     / auto-increment, load next char
    // 0202: TLS             / print it
    // 0203: CLA CLL
    // 0204: ISZ Z 21        / increment counter
    // 0205: JMP 0201        / loop
    // 0206: HLT
    load_program(00200, {
        opr1(1, 1, 0, 0, 0, 0, 0, 0),  // 0200: CLA CLL
        mri(TAD_OP, 1, 0, 010),          // 0201: TAD I Z 10 (auto-incr + indirect)
        06046,                            // 0202: TLS
        opr1(1, 1, 0, 0, 0, 0, 0, 0),  // 0203: CLA CLL
        mri(ISZ_OP, 0, 0, 021),          // 0204: ISZ Z 21
        mri(JMP_OP, 0, 1, 001),          // 0205: JMP 0201
        opr2(0, 0, 0, 0, 0, 0, 1),      // 0206: HLT
    });
    full_reset();
    dut->tty_ready = 1;

    std::string output;
    int cycles = 0;
    while (!dut->dbg_halted && cycles < 50000) {
        tick();
        if (dut->tty_data_valid) {
            output += (char)dut->tty_data;
        }
        cycles++;
    }

    if (output == hello) {
        printf("  PASS Hello World output: \"%s\"\n", "HELLO\\r\\n");
        tests_passed++;
    } else {
        printf("  FAIL Hello World output: expected \"HELLO\\r\\n\", got \"");
        for (char c : output) {
            if (c >= 32 && c < 127)
                printf("%c", c);
            else
                printf("\\x%02x", (unsigned char)c);
        }
        printf("\" (len=%zu)\n", output.size());
        tests_failed++;
    }
}

// Main
int main(int argc, char **argv) {
    Verilated::commandArgs(argc, argv);
    Verilated::traceEverOn(true);

    dut = new Vpdp8s;
    tfp = new VerilatedVcdC;
    dut->trace(tfp, 99);
    tfp->open("trace.vcd");

    printf("PDP-8/S Bit-Serial Processor — Test Suite\n");
    printf("==========================================\n");

    test_and();
    test_tad();
    test_isz();
    test_dca();
    test_jms();
    test_jmp();
    test_opr1();
    test_opr2();
    test_indirect();
    test_autoincrement();
    test_current_page();
    test_tty();
    test_kbd();
    test_counting_loop();
    test_hello_world();

    printf("\n==========================================\n");
    printf("Results: %d PASSED, %d FAILED\n", tests_passed, tests_failed);
    printf("==========================================\n");

    tfp->close();
    delete tfp;
    delete dut;

    return tests_failed > 0 ? 1 : 0;
}
