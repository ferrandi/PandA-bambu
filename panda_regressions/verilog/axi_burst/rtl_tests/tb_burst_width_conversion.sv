module tb_burst_width_conversion #(
    parameter integer AXI_BITS = 128,
    parameter integer WORD_BITS = 32,
    parameter integer FAST_STORE_ACK = 1,
    parameter integer MAX_BURST = 3,
    parameter integer FIFO_DEPTH = 4
);
    localparam integer AXI_BYTES = AXI_BITS / 8;
    localparam integer WORD_BYTES = WORD_BITS / 8;
    localparam integer AXI_SIZE = $clog2(AXI_BYTES);
    localparam integer WORD_SIZE = $clog2(WORD_BYTES);

    logic clock = 0;
    always #5 clock = ~clock;
    logic reset = 0;
    logic read_start = 0, write_start = 0;
    logic [1:0] read_opcode, write_opcode;
    logic [31:0] read_address, write_address, read_count, write_count;
    logic [WORD_BITS-1:0] write_data;
    wire [WORD_BITS-1:0] read_data;
    wire read_done, write_done, read_fault, write_fault;

    wire [31:0] araddr, awaddr;
    wire [7:0] arlen, awlen;
    wire [2:0] arsize, awsize;
    wire [1:0] arburst, awburst;
    wire arid, awid, arvalid, rready, awvalid, wvalid, wlast, bready;
    wire [AXI_BITS-1:0] wdata;
    wire [AXI_BYTES-1:0] wstrb;
    logic [AXI_BITS-1:0] rdata;
    logic rvalid, rlast;
    logic bvalid;
    integer cycle = 0;
    wire arready = (cycle % 9) > 2;
    wire awready = (cycle % 11) > 4;

    MinimalAXI4MasterPipelined #(
        .BITSIZE_m_axi_rdata(AXI_BITS), .BITSIZE_out1(WORD_BITS),
        .FIFO_DEPTH(FIFO_DEPTH), .MAX_OUTSTANDING(4), .B_MAX(MAX_BURST)
    ) reader (
        .clock(clock), .reset(reset), .start(read_start), .peer_fault(1'b0),
        .in1(read_opcode), .in2(32'(WORD_BITS)), .in3(32'b0), .in4(read_address), .in5(read_count),
        .done(read_done), .out1(read_data), .fault(read_fault),
        .m_axi_araddr(araddr), .m_axi_arlen(arlen), .m_axi_arsize(arsize), .m_axi_arburst(arburst),
        .m_axi_arid(arid), .m_axi_arvalid(arvalid), .m_axi_arready(arready), .m_axi_rdata(rdata),
        .m_axi_rresp(2'b00), .m_axi_rid(1'b0), .m_axi_rlast(rlast), .m_axi_rvalid(rvalid), .m_axi_rready(rready)
    );

    integer aw_count = 0, w_burst = 0, b_count = 0;
    wire wready = (w_burst < aw_count) && ((cycle % 13) > 7);
    MinimalAXI4MasterPipelinedWrite #(
        .BITSIZE_m_axi_wdata(AXI_BITS), .BITSIZE_m_axi_wstrb(AXI_BYTES),
        .BITSIZE_in3(WORD_BITS), .FIFO_DEPTH(FIFO_DEPTH), .MAX_OUTSTANDING(4), .B_MAX(MAX_BURST),
        .FAST_STORE_ACK(FAST_STORE_ACK)
    ) writer (
        .clock(clock), .reset(reset), .start(write_start), .peer_fault(1'b0),
        .in1(write_opcode), .in2(32'(WORD_BITS)), .in3(write_data), .in4(write_address), .in5(write_count),
        .done(write_done), .out1(), .fault(write_fault),
        .m_axi_awaddr(awaddr), .m_axi_awlen(awlen), .m_axi_awsize(awsize), .m_axi_awburst(awburst),
        .m_axi_awid(awid), .m_axi_awvalid(awvalid), .m_axi_awready(awready),
        .m_axi_wdata(wdata), .m_axi_wstrb(wstrb), .m_axi_wlast(wlast), .m_axi_wvalid(wvalid), .m_axi_wready(wready),
        .m_axi_bresp(2'b00), .m_axi_bid(1'b0), .m_axi_bvalid(bvalid), .m_axi_bready(bready)
    );

    function automatic byte memory_byte(input integer address);
        return 8'(address ^ (address >> 4) ^ (address >> 8));
    endfunction

    function automatic logic [WORD_BITS-1:0] memory_word(input integer address);
        for (integer lane = 0; lane < WORD_BYTES; lane++)
            memory_word[lane * 8 +: 8] = memory_byte(address + lane);
    endfunction

    integer read_first, read_end, next_ar, next_aw, write_first, write_end;
    integer ar_count = 0, r_burst = 0;
    integer r_address[256], r_length[256], r_bytes[256];
    integer w_address[256], w_length[256];
    integer r_index = 0, w_index = 0;
    integer written_bytes = 0, narrow_reads = 0, wide_reads = 0, max_reads_inflight = 0;
    logic stalled_ar = 0, stalled_aw = 0, stalled_w = 0;
    logic [42:0] old_ar, old_aw;
    logic [AXI_BITS+AXI_BYTES:0] old_w;

    // Both channels keep descriptors in issue order, independently of the
    // frontend. Hold each payload until handshake and insert repeatable stalls.
    always @(posedge clock) begin
        if (reset) begin
            cycle <= cycle + 1;
            if (read_fault || write_fault || cycle > 10000)
                $fatal(1, "Fault or timeout cycle=%0d read=%b write=%b", cycle, read_fault, write_fault);
            if (stalled_ar && (!arvalid || old_ar !== {araddr, arlen, arsize}))
                $fatal(1, "AR changed during a stall");
            if (stalled_aw && (!awvalid || old_aw !== {awaddr, awlen, awsize}))
                $fatal(1, "AW changed during a stall");
            if (stalled_w && (!wvalid || old_w !== {wdata, wstrb, wlast}))
                $fatal(1, "W changed during a stall");
            stalled_ar <= arvalid && !arready;
            stalled_aw <= awvalid && !awready;
            stalled_w <= wvalid && !wready;
            old_ar <= {araddr, arlen, arsize};
            old_aw <= {awaddr, awlen, awsize};
            old_w <= {wdata, wstrb, wlast};

            if (arvalid && arready) begin
                integer bytes_per_beat, bytes_in_burst;
                bytes_per_beat = 1 << arsize;
                bytes_in_burst = (int'(arlen) + 1) * bytes_per_beat;
                if (araddr != next_ar || araddr < read_first || araddr + bytes_in_burst > read_end ||
                    (arsize != AXI_SIZE && arsize != WORD_SIZE) || araddr % bytes_per_beat != 0 ||
                    int'(arlen) >= MAX_BURST || (araddr % 4096) + bytes_in_burst > 4096 ||
                    arburst != 2'b01 || arid != 0)
                    $fatal(1, "Invalid AR addr=%h bytes=%0d expected=%h", araddr, bytes_in_burst, next_ar);
                if (arsize == AXI_SIZE)
                    wide_reads <= wide_reads + 1;
                else
                    narrow_reads <= narrow_reads + 1;
                r_address[ar_count] <= int'(araddr);
                r_length[ar_count] <= int'(arlen);
                r_bytes[ar_count] <= bytes_per_beat;
                ar_count <= ar_count + 1;
                next_ar <= next_ar + bytes_in_burst;
            end
            if (ar_count - r_burst > max_reads_inflight)
                max_reads_inflight <= ar_count - r_burst;
            if (rvalid && rready) begin
                rvalid <= 0;
                r_index <= rlast ? 0 : r_index + 1;
                if (rlast) r_burst <= r_burst + 1;
            end else if (!rvalid && r_burst < ar_count && (cycle % 19) > 11) begin
                integer address, lane_zero;
                address = r_address[r_burst] + r_index * r_bytes[r_burst];
                lane_zero = address % AXI_BYTES;
                for (integer lane = 0; lane < AXI_BYTES; lane++)
                    rdata[8 * lane +: 8] <= (lane >= lane_zero && lane < lane_zero + r_bytes[r_burst]) ?
                        memory_byte(address - lane_zero + lane) : 8'hde;
                rlast <= r_index == r_length[r_burst];
                rvalid <= 1;
            end

            if (awvalid && awready) begin
                integer bytes_in_burst;
                bytes_in_burst = (int'(awlen) + 1) * AXI_BYTES;
                if (awaddr != next_aw || awaddr >= write_end || awsize != AXI_SIZE ||
                    int'(awlen) >= MAX_BURST || (awaddr % 4096) + bytes_in_burst > 4096 ||
                    awburst != 2'b01 || awid != 0)
                    $fatal(1, "Invalid AW addr=%h bytes=%0d expected=%h", awaddr, bytes_in_burst, next_aw);
                w_address[aw_count] <= int'(awaddr);
                w_length[aw_count] <= int'(awlen);
                aw_count <= aw_count + 1;
                next_aw <= next_aw + bytes_in_burst;
            end
            if (wvalid && wready) begin
                integer address, enabled_bytes;
                logic expected_strobe;
                enabled_bytes = 0;
                if (wlast !== (w_index == w_length[w_burst]))
                    $fatal(1, "Invalid WLAST on write burst %0d, beat %0d", w_burst, w_index);
                for (integer lane = 0; lane < AXI_BYTES; lane++) begin
                    address = w_address[w_burst] + w_index * AXI_BYTES + lane;
                    expected_strobe = address >= write_first && address < write_end;
                    if (wstrb[lane] !== expected_strobe ||
                        (expected_strobe && wdata[8 * lane +: 8] !== memory_byte(address)))
                        $fatal(1, "Invalid W byte addr=%h strobe=%b expected=%b data=%h expected=%h",
                               address, wstrb[lane], expected_strobe, wdata[8 * lane +: 8], memory_byte(address));
                    enabled_bytes += int'(expected_strobe);
                end
                written_bytes <= written_bytes + enabled_bytes;
                w_index <= wlast ? 0 : w_index + 1;
                if (wlast) w_burst <= w_burst + 1;
            end
            if (bvalid && bready) begin
                b_count <= b_count + 1;
                bvalid <= 0;
            end else if (!bvalid && b_count < w_burst && (cycle % 23) > 17)
                bvalid <= 1;
        end
    end

    task automatic read_command(input logic [1:0] opcode, input integer address, input integer count);
        @(negedge clock);
        read_start = 1;
        read_opcode = opcode;
        read_address = address;
        read_count = count;
        do @(posedge clock); while (!read_done);
        if (opcode == 0 && read_data !== memory_word(address))
            $fatal(1, "Invalid read addr=%h data=%h expected=%h", address, read_data, memory_word(address));
    endtask

    task automatic write_command(input logic [1:0] opcode, input integer address, input integer count);
        @(negedge clock);
        write_start = 1;
        write_opcode = opcode;
        write_address = address;
        write_data = memory_word(address);
        write_count = count;
        do @(posedge clock); while (!write_done);
    endtask

    task automatic region(input integer base, input integer count);
        integer saved_bytes;
        @(negedge clock);
        read_first = base;
        read_end = base + count * WORD_BYTES;
        next_ar = base;
        write_first = base;
        write_end = read_end;
        next_aw = base / AXI_BYTES * AXI_BYTES;
        saved_bytes = written_bytes;
        fork
            begin
                read_command(2, base, count);
                @(negedge clock);
                read_start = 0;
                repeat (25) @(negedge clock);
                for (integer word_index = 0; word_index < count; word_index++)
                    read_command(0, base + word_index * WORD_BYTES, 0);
                @(negedge clock);
                read_start = 0;
            end
            begin
                write_command(2, base, count);
                for (integer word_index = 0; word_index < count; word_index++)
                    write_command(1, base + word_index * WORD_BYTES, 0);
                write_command(3, base, 0);
                if (b_count != aw_count || written_bytes - saved_bytes != count * WORD_BYTES)
                    $fatal(1, "Premature DRAIN with %0d of %0d bytes written", written_bytes - saved_bytes,
                           count * WORD_BYTES);
                @(negedge clock);
                write_start = 0;
            end
        join
        if (next_ar != read_end || ar_count != r_burst)
            $fatal(1, "Read commands did not consume the exact configured region");
    endtask

    initial begin
        rvalid = 0;
        bvalid = 0;
        repeat (3) @(negedge clock);
        reset = 1;
        region(2048 + WORD_BYTES, 3 * AXI_BYTES / WORD_BYTES + 2);
        region(4096 - WORD_BYTES, 7 * AXI_BYTES / WORD_BYTES + 2);
        region(8192, 8 * AXI_BYTES / WORD_BYTES);
        region(12288 + AXI_BYTES - WORD_BYTES, 1);
        region(16384 + WORD_BYTES, 0);
        if (wide_reads == 0 || (AXI_BITS != WORD_BITS && narrow_reads == 0) ||
            (FIFO_DEPTH > MAX_BURST && max_reads_inflight < 2))
            $fatal(1, "Incomplete coverage wide=%0d narrow=%0d inflight=%0d",
                   wide_reads, narrow_reads, max_reads_inflight);
        $display("AXI_BURST_WIDTH_CONVERSION PASS word=%0d axi=%0d fast=%0d max_burst=%0d fifo=%0d",
                 WORD_BITS, AXI_BITS, FAST_STORE_ACK, MAX_BURST, FIFO_DEPTH);
        $finish;
    end
endmodule
