VERILATOR = verilator
VFLAGS = --cc --exe --build --trace -Wall
TOP = pdp8s

all: build

build:
	$(VERILATOR) $(VFLAGS) rtl/$(TOP).v tb/tb_$(TOP).cpp -o $(TOP)_tb --top-module $(TOP) --Mdir obj_dir

run: build
	./obj_dir/$(TOP)_tb

top:
	$(VERILATOR) $(VFLAGS) rtl/pdp8s.v rtl/tty_uart.v rtl/pdp8s_top.v \
		tb/tb_pdp8s_top.cpp -o pdp8s_top_tb --top-module pdp8s_top --Mdir obj_dir_top

run-top: top
	./obj_dir_top/pdp8s_top_tb

interactive:
	$(VERILATOR) $(VFLAGS) rtl/pdp8s.v rtl/tty_uart.v rtl/pdp8s_top.v \
		tb/tb_interactive.cpp -o pdp8s_interactive \
		--top-module pdp8s_top --Mdir obj_dir_interactive

run-interactive: interactive
	./obj_dir_interactive/pdp8s_interactive

clean:
	rm -rf obj_dir obj_dir_top obj_dir_interactive trace.vcd trace_top.vcd

.PHONY: all build run top run-top interactive run-interactive clean
