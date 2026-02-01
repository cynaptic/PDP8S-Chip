module pdp8s (
    input  wire        clk,
    input  wire        rst_n,

    input  wire        mem_load_en,
    input  wire [11:0] mem_load_addr,
    input  wire [11:0] mem_load_data,

    output reg         tty_data_valid,
    output reg  [7:0]  tty_data,
    input  wire        tty_ready,

    input  wire        kbd_data_valid,
    input  wire [7:0]  kbd_data,
    output reg         kbd_data_read,

    output wire [11:0] dbg_ac,
    output wire        dbg_link,
    output wire [11:0] dbg_pc,
    output wire [11:0] dbg_ma,
    output wire [11:0] dbg_mb,
    output wire [11:0] dbg_ir,
    output wire        dbg_halted,
    output wire [4:0]  dbg_state,

    input  wire [11:0] sr
);

    localparam [4:0]
        S_FETCH       = 5'd0,
        S_INC_PC      = 5'd1,
        S_DECODE      = 5'd2,
        S_DEFER       = 5'd3,
        S_AUTOINC     = 5'd4,
        S_AUTOINC_WB  = 5'd5,
        S_OPERAND_RD  = 5'd6,
        S_EXEC_AND    = 5'd7,
        S_EXEC_TAD    = 5'd8,
        S_EXEC_ISZ    = 5'd9,
        S_EXEC_ISZ_WB = 5'd10,
        S_EXEC_DCA    = 5'd11,
        S_EXEC_JMS    = 5'd12,
        S_EXEC_JMS2   = 5'd13,
        S_EXEC_JMP    = 5'd14,
        S_OPR1_CLA    = 5'd15,
        S_OPR1_CMA    = 5'd16,
        S_OPR1_IAC    = 5'd17,
        S_OPR1_ROT    = 5'd18,
        S_OPR2        = 5'd19,
        S_EXEC_IOT    = 5'd21,
        S_HALT        = 5'd22;

    reg [11:0] ac;
    reg        link;
    reg [11:0] pc;
    reg [11:0] mb;
    reg [11:0] ma;
    reg [11:0] ir;
    reg        carry;
    reg [3:0]  bit_ctr;
    reg        is_zero;
    reg [4:0]  state;
    reg        halted;

    reg [4:0]  saved_page;

    reg        kbd_flag;
    reg [7:0]  kbd_buf;
    reg        kbd_data_valid_prev;

    reg        tty_flag;

    reg [11:0] mem [0:4095];

    reg        mem_wr_en;
    reg [11:0] mem_wr_data;
    reg [11:0] mem_wr_addr;

    assign dbg_ac     = ac;
    assign dbg_link   = link;
    assign dbg_pc     = pc;
    assign dbg_ma     = ma;
    assign dbg_mb     = mb;
    assign dbg_ir     = ir;
    assign dbg_halted = halted;
    assign dbg_state  = state;

    reg add_a, add_b;
    wire add_sum, add_cout;
    assign {add_cout, add_sum} = add_a + add_b + carry;

    always @(*) begin
        add_a = 1'b0;
        add_b = 1'b0;
        case (state)
            S_INC_PC:    begin add_a = pc[0]; add_b = 1'b0; end
            S_EXEC_TAD:  begin add_a = ac[0]; add_b = mb[0]; end
            S_EXEC_ISZ:  begin add_a = mb[0]; add_b = 1'b0; end
            S_EXEC_JMS2: begin add_a = mb[0]; add_b = 1'b0; end
            S_OPR1_IAC:  begin add_a = ac[0]; add_b = 1'b0; end
            S_AUTOINC:   begin add_a = mb[0]; add_b = 1'b0; end
            default: ;
        endcase
    end

    wire [4:0] ea_page;
    wire [11:0] ea;
    assign ea_page = ir[7] ? saved_page : 5'b00000;
    assign ea = {ea_page, ir[6:0]};

    wire [2:0] opcode;
    assign opcode = ir[11:9];

    wire is_autoincr_loc;
    assign is_autoincr_loc = (ma[11:4] == 8'b0) && ma[3];

    wire [5:0] iot_device;
    wire [2:0] iot_op;
    assign iot_device = ir[8:3];
    assign iot_op = ir[2:0];

    always @(posedge clk) begin
        if (mem_load_en) begin
            mem[mem_load_addr] <= mem_load_data;
        end else if (mem_wr_en) begin
            mem[mem_wr_addr] <= mem_wr_data;
        end
    end

    always @(posedge clk or negedge rst_n) begin
        if (!rst_n) begin
            ac <= 12'b0;
            link <= 1'b0;
            pc <= 12'o0200;
            mb <= 12'b0;
            ma <= 12'b0;
            ir <= 12'b0;
            carry <= 1'b0;
            bit_ctr <= 4'b0;
            is_zero <= 1'b1;
            state <= S_FETCH;
            halted <= 1'b0;
            saved_page <= 5'b0;
            kbd_flag <= 1'b0;
            kbd_buf <= 8'b0;
            kbd_data_valid_prev <= 1'b0;
            tty_flag <= 1'b0;
            tty_data_valid <= 1'b0;
            tty_data <= 8'b0;
            kbd_data_read <= 1'b0;
            mem_wr_en <= 1'b0;
            mem_wr_data <= 12'b0;
            mem_wr_addr <= 12'b0;
        end else begin
            tty_data_valid <= 1'b0;
            kbd_data_read <= 1'b0;
            mem_wr_en <= 1'b0;

            kbd_data_valid_prev <= kbd_data_valid;
            if (kbd_data_valid && !kbd_data_valid_prev) begin
                kbd_flag <= 1'b1;
                kbd_buf <= kbd_data;
            end

            tty_flag <= tty_ready;

            case (state)
                // FETCH: MB = mem[PC], save current page
                S_FETCH: begin
                    ma <= pc;
                    mb <= mem[pc];
                    saved_page <= pc[11:7];
                    state <= S_INC_PC;
                    bit_ctr <= 4'd0;
                    carry <= 1'b1;
                end

                // INC_PC: PC = PC + 1 (bit-serial, 12 clocks)
                S_INC_PC: begin
                    pc <= {add_sum, pc[11:1]};
                    carry <= add_cout;

                    if (bit_ctr == 4'd11) begin
                        ir <= mb;
                        state <= S_DECODE;
                        bit_ctr <= 4'd0;
                    end else begin
                        bit_ctr <= bit_ctr + 4'd1;
                    end
                end

                // DECODE: Compute EA, determine path
                S_DECODE: begin
                    case (ir[11:9])
                        3'o0, 3'o1, 3'o2, 3'o3, 3'o4, 3'o5: begin
                            ma <= ea;
                            if (ir[8]) begin
                                state <= S_DEFER;
                            end else begin
                                case (ir[11:9])
                                    3'o0, 3'o1, 3'o2, 3'o3: state <= S_OPERAND_RD;
                                    3'o4: state <= S_EXEC_JMS;
                                    3'o5: state <= S_EXEC_JMP;
                                    default: ;
                                endcase
                            end
                        end
                        3'o6: state <= S_EXEC_IOT;
                        3'o7: begin
                            if (!ir[8])
                                state <= S_OPR1_CLA;
                            else
                                state <= S_OPR2;
                        end
                    endcase
                end

                // DEFER: MB = mem[MA] (indirect read)
                S_DEFER: begin
                    mb <= mem[ma];
                    if (is_autoincr_loc) begin
                        state <= S_AUTOINC;
                        bit_ctr <= 4'd0;
                        carry <= 1'b1;
                        is_zero <= 1'b1;
                    end else begin
                        case (opcode)
                            3'o4: begin // JMS
                                ma <= mem[ma];
                                state <= S_EXEC_JMS;
                            end
                            3'o5: begin // JMP
                                ma <= mem[ma];
                                state <= S_EXEC_JMP;
                            end
                            default: state <= S_OPERAND_RD;
                        endcase
                    end
                end

                // AUTOINC: MB = MB + 1 (bit-serial, 12 clocks)
                S_AUTOINC: begin
                    mb <= {add_sum, mb[11:1]};
                    carry <= add_cout;
                    if (bit_ctr == 4'd0) is_zero <= ~add_sum;
                    else if (add_sum) is_zero <= 1'b0;

                    if (bit_ctr == 4'd11) begin
                        state <= S_AUTOINC_WB;
                        bit_ctr <= 4'd0;
                    end else begin
                        bit_ctr <= bit_ctr + 4'd1;
                    end
                end

                // AUTOINC_WB: Write back incremented value, use as EA
                S_AUTOINC_WB: begin
                    mem_wr_en <= 1'b1;
                    mem_wr_addr <= ma;
                    mem_wr_data <= mb;
                    ma <= mb;
                    case (opcode)
                        3'o0, 3'o1, 3'o2, 3'o3: state <= S_OPERAND_RD;
                        3'o4: state <= S_EXEC_JMS;
                        3'o5: state <= S_EXEC_JMP;
                        default: state <= S_FETCH;
                    endcase
                end

                // OPERAND_RD: MB = mem[MA]
                S_OPERAND_RD: begin
                    if (ir[8] && !is_autoincr_loc) begin
                        ma <= mb;
                        mb <= mem[mb];
                    end else begin
                        mb <= mem[ma];
                    end
                    bit_ctr <= 4'd0;
                    carry <= 1'b0;
                    is_zero <= 1'b1;

                    case (opcode)
                        3'o0: state <= S_EXEC_AND;
                        3'o1: state <= S_EXEC_TAD;
                        3'o2: begin
                            state <= S_EXEC_ISZ;
                            carry <= 1'b1;
                        end
                        3'o3: state <= S_EXEC_DCA;
                        default: state <= S_FETCH;
                    endcase
                end

                // EXEC_AND: AC = AC & MB (bit-serial, 12 clocks)
                S_EXEC_AND: begin
                    ac <= {(ac[0] & mb[0]), ac[11:1]};
                    mb <= {mb[0], mb[11:1]};

                    if (bit_ctr == 4'd11) begin
                        state <= S_FETCH;
                        bit_ctr <= 4'd0;
                    end else begin
                        bit_ctr <= bit_ctr + 4'd1;
                    end
                end

                // EXEC_TAD: {L,AC} = AC + MB (bit-serial, 12 clocks)
                S_EXEC_TAD: begin
                    ac <= {add_sum, ac[11:1]};
                    mb <= {mb[0], mb[11:1]};
                    carry <= add_cout;

                    if (bit_ctr == 4'd11) begin
                        link <= link ^ add_cout;
                        state <= S_FETCH;
                        bit_ctr <= 4'd0;
                    end else begin
                        bit_ctr <= bit_ctr + 4'd1;
                    end
                end

                // EXEC_ISZ: MB = MB + 1 (bit-serial, 12 clocks)
                S_EXEC_ISZ: begin
                    mb <= {add_sum, mb[11:1]};
                    carry <= add_cout;
                    if (bit_ctr == 4'd0) is_zero <= ~add_sum;
                    else if (add_sum) is_zero <= 1'b0;

                    if (bit_ctr == 4'd11) begin
                        state <= S_EXEC_ISZ_WB;
                        bit_ctr <= 4'd0;
                    end else begin
                        bit_ctr <= bit_ctr + 4'd1;
                    end
                end

                // EXEC_ISZ_WB: Write back, skip if zero
                S_EXEC_ISZ_WB: begin
                    mem_wr_en <= 1'b1;
                    mem_wr_addr <= ma;
                    mem_wr_data <= mb;
                    if (is_zero) begin
                        pc <= pc + 12'd1;
                    end
                    state <= S_FETCH;
                end

                // EXEC_DCA: mem[MA] = AC; AC = 0
                S_EXEC_DCA: begin
                    mem_wr_en <= 1'b1;
                    mem_wr_addr <= ma;
                    mem_wr_data <= ac;
                    ac <= 12'b0;
                    state <= S_FETCH;
                end

                // EXEC_JMS: mem[MA] = PC (store return address)
                S_EXEC_JMS: begin
                    mem_wr_en <= 1'b1;
                    mem_wr_addr <= ma;
                    mem_wr_data <= pc;
                    state <= S_EXEC_JMS2;
                    bit_ctr <= 4'd0;
                    carry <= 1'b1;
                    mb <= ma;
                end

                // EXEC_JMS2: PC = MA + 1 (bit-serial, 12 clocks)
                S_EXEC_JMS2: begin
                    pc <= {add_sum, pc[11:1]};
                    mb <= {mb[0], mb[11:1]};
                    carry <= add_cout;

                    if (bit_ctr == 4'd11) begin
                        state <= S_FETCH;
                        bit_ctr <= 4'd0;
                    end else begin
                        bit_ctr <= bit_ctr + 4'd1;
                    end
                end

                // EXEC_JMP: PC = MA
                S_EXEC_JMP: begin
                    pc <= ma;
                    state <= S_FETCH;
                end

                // OPR Group 1, Step 1: CLA / CLL
                S_OPR1_CLA: begin
                    if (ir[7]) ac <= 12'b0;
                    if (ir[6]) link <= 1'b0;
                    state <= S_OPR1_CMA;
                end

                // OPR Group 1, Step 2: CMA / CML
                S_OPR1_CMA: begin
                    if (ir[5]) ac <= ~ac;
                    if (ir[4]) link <= ~link;
                    if (ir[0]) begin
                        state <= S_OPR1_IAC;
                        bit_ctr <= 4'd0;
                        carry <= 1'b1;
                    end else begin
                        state <= S_OPR1_ROT;
                    end
                end

                // OPR Group 1, Step 3: IAC (bit-serial, 12 clocks)
                S_OPR1_IAC: begin
                    ac <= {add_sum, ac[11:1]};
                    carry <= add_cout;

                    if (bit_ctr == 4'd11) begin
                        link <= link ^ add_cout;
                        state <= S_OPR1_ROT;
                        bit_ctr <= 4'd0;
                    end else begin
                        bit_ctr <= bit_ctr + 4'd1;
                    end
                end

                // OPR Group 1, Step 4: Rotate
                S_OPR1_ROT: begin
                    if (ir[3] && ir[2]) begin
                    end else if (ir[3]) begin
                        if (ir[1]) begin
                            // RTR: rotate right twice
                            ac <= {ac[0], link, ac[11:2]};
                            link <= ac[1];
                        end else begin
                            // RAR: rotate right once
                            ac <= {link, ac[11:1]};
                            link <= ac[0];
                        end
                    end else if (ir[2]) begin
                        if (ir[1]) begin
                            // RTL: rotate left twice
                            ac <= {ac[9:0], link, ac[11]};
                            link <= ac[10];
                        end else begin
                            // RAL: rotate left once
                            ac <= {ac[10:0], link};
                            link <= ac[11];
                        end
                    end
                    state <= S_FETCH;
                end

                // OPR Group 2
                S_OPR2: begin
                    if (ir[0]) begin
                        // Group 3 — NOP
                        state <= S_FETCH;
                    end else begin
                        reg skip;
                        skip = 1'b0;

                        if (!ir[3]) begin
                            // OR group
                            if (ir[6] && ac[11])        skip = 1'b1; // SMA
                            if (ir[5] && (ac == 12'b0)) skip = 1'b1; // SZA
                            if (ir[4] && link)           skip = 1'b1; // SNL
                        end else begin
                            // AND group (inverted sense)
                            skip = 1'b1;
                            if (ir[6] && ac[11])        skip = 1'b0; // SPA: fail if negative
                            if (ir[5] && (ac == 12'b0)) skip = 1'b0; // SNA: fail if zero
                            if (ir[4] && link)           skip = 1'b0; // SZL: fail if L=1
                        end

                        if (!ir[6] && !ir[5] && !ir[4]) skip = 1'b0;

                        if (skip) pc <= pc + 12'd1;

                        // CLA
                        if (ir[7]) ac <= 12'b0;

                        // OSR: AC = AC | SR
                        if (ir[2]) begin
                            if (ir[7])
                                ac <= sr;
                            else
                                ac <= ac | sr;
                        end

                        // HLT
                        if (ir[1]) begin
                            halted <= 1'b1;
                            state <= S_HALT;
                        end else begin
                            state <= S_FETCH;
                        end
                    end
                end

                // IOT execution
                S_EXEC_IOT: begin
                    case (iot_device)
                        6'o03: begin // KBD
                            if (iot_op[0]) begin // KSF
                                if (kbd_flag) pc <= pc + 12'd1;
                            end
                            if (iot_op[1]) begin // KCC
                                ac <= 12'b0;
                                kbd_flag <= 1'b0;
                                kbd_data_read <= 1'b1;
                            end
                            if (iot_op[2]) begin // KRS
                                if (iot_op[1])
                                    ac <= {4'b0, kbd_buf}; // KRB: cleared then loaded
                                else
                                    ac <= ac | {4'b0, kbd_buf};
                            end
                        end
                        6'o04: begin // TTY
                            if (iot_op[0]) begin // TSF
                                if (tty_flag) pc <= pc + 12'd1;
                            end
                            if (iot_op[1]) begin // TCF
                                tty_flag <= 1'b0;
                            end
                            if (iot_op[2]) begin // TPC
                                tty_data <= ac[7:0];
                                tty_data_valid <= 1'b1;
                            end
                        end
                        default: ; // NOP
                    endcase
                    state <= S_FETCH;
                end

                // HALT
                S_HALT: begin
                    // Stay halted
                end

                default: state <= S_FETCH;
            endcase
        end
    end

endmodule
