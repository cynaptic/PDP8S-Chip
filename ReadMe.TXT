PDP-8/S Bit-Serial Processor
=============================

Verilog implementation of a PDP-8/S minicomputer with bit-serial ALU,
4K x 12-bit memory, UART bridge, and Verilator testbenches.


Architecture
------------

The PDP-8/S processes data one bit at a time through a 1-bit full adder,
shifting 12-bit words across 12 clock cycles per operation. This matches
the original hardware design from 1966.

  - 12-bit accumulator (AC) with Link carry bit
  - 12-bit program counter (PC), starts at 0200 octal
  - 4096 words of 12-bit memory
  - Switch register (SR) for front-panel input
  - Keyboard (device 03) and TTY (device 04) I/O


Instruction Set
---------------

  Memory Reference            Operate Group 1         Operate Group 2
  ----------------            ---------------         ---------------
  AND  (0xxx)  Logical AND    CLA  Clear AC           SMA  Skip if AC < 0
  TAD  (1xxx)  Add to AC      CLL  Clear Link         SZA  Skip if AC = 0
  ISZ  (2xxx)  Incr & skip    CMA  Complement AC      SNL  Skip if Link = 1
  DCA  (3xxx)  Store AC       CML  Complement Link    SPA  Skip if AC >= 0
  JMS  (4xxx)  Subroutine     IAC  Increment AC       SNA  Skip if AC != 0
  JMP  (5xxx)  Jump           RAR  Rotate right       SZL  Skip if Link = 0
                               RAL  Rotate left        OSR  OR switch reg
  I/O Transfer                 RTR  Rotate right x2    HLT  Halt
  ----------                   RTL  Rotate left x2
  IOT  (6xxx)  Device I/O

  Addressing: zero-page, current-page, indirect, auto-increment (0010-0017)


Files
-----

  rtl/pdp8s.v           CPU core — state machine, bit-serial ALU, memory
  rtl/tty_uart.v        UART bridge — 8N1 serial TX/RX with handshaking
  rtl/pdp8s_top.v       Top-level — wires CPU to UART bridge

  tb/tb_pdp8s.cpp       CPU test suite (47 assertions across 15 tests)
  tb/tb_pdp8s_top.cpp   UART integration tests (5 assertions across 4 tests)
  tb/tb_interactive.cpp  Interactive terminal console

  Makefile              Build targets


Prerequisites
-------------

  - Verilator   (Verilog simulator, https://www.veripool.org/verilator/)
  - g++         (C++11 or later)
  - make


Building & Running
------------------

  make run               Run CPU core tests (47 checks)
  make run-top           Run UART integration tests (5 checks)
  make run-interactive   Launch interactive console
  make clean             Remove build artifacts

  Individual build targets (without running):
  make build             Build CPU testbench
  make top               Build UART integration testbench
  make interactive       Build interactive console


Interactive Console
-------------------

  make run-interactive

Connects your terminal directly to the simulated PDP-8/S through the UART
bridge. A built-in echo program runs at startup — characters you type travel
through the UART RX into the CPU's keyboard buffer, the CPU reads and echoes
them back out through TTY, the UART TX serializes the output, and it appears
on your terminal. Enter sends CR which the PDP-8 program converts to CRLF.

Press Ctrl-C to quit. Terminal settings are restored on exit.

The echo path for each keystroke:

  terminal -> stdin -> UART RX driver -> uart_rx pin -> UART bridge ->
  kbd_data -> CPU KRB -> CPU TLS -> tty_data -> UART bridge ->
  uart_tx pin -> UART TX monitor -> stdout -> terminal


Waveform Viewing
----------------

CPU and UART tests produce VCD trace files:

  gtkwave trace.vcd         CPU core traces
  gtkwave trace_top.vcd     UART integration traces

The interactive console does not generate traces.


Parameters
----------

Configurable in pdp8s_top.v:

  CLK_FREQ     Clock frequency in Hz    (default: 50000000)
  BAUD_RATE    UART baud rate in bps    (default: 115200)

CLKS_PER_BIT = CLK_FREQ / BAUD_RATE = 434 at default settings.
