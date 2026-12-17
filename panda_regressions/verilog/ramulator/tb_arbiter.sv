// Copyright (C) 2026 Politecnico di Milano
// SPDX-License-Identifier: MIT
module tb_arbiter #(parameter DEPTH = 2);
import "DPI-C" function int unsigned m_next(input int unsigned state);
reg clock = 0;
always #5 clock = !clock;
reg reset = 1, setup_port = 0, done_port = 0;
reg hold_responses = 1;
reg [1:0] oe = 0;
reg [127:0] addr = 0;
reg [5:0] request_tag = 0;
reg [1:0] oe_next = 0;
reg [127:0] addr_next = 0;
reg [5:0] request_tag_next = 0;
always @(negedge clock)
begin
 oe <= oe_next;
 addr <= addr_next;
 request_tag <= request_tag_next;
end
wire [1:0] memory_ready, request_bp, response_bp;
wire [1:0] inactive_response_bp;
wire [127:0] memory_data;
wire [11:0] bus_request_tag, sibling_request_tag, bus_response_tag;
// In one round channel 1 belongs to a sibling with the same requester selector.
// Send its owner ID through memory so both responses reach the filter together.
reg sibling_round = 0;
wire [1:0] sibling_oe = sibling_round ? 2'b10 : 2'b00;
wire [11:0] memory_request_tag = bus_request_tag | sibling_request_tag;
wire [1:0] sibling_bus_oe, sibling_response_bp;
wire [3:0] sibling_ready, sibling_tag;
wire [255:0] sibling_data;
wire [5:0] memory_tag;
wire [1:0] local_ready, local_bp, bus_oe, bus_we;
reg inject = 0;
reg [11:0] injected_tag = 0;
reg [1:0] injected_we = 0;
wire [3:0] ready, tag;
wire [255:0] data;
wire [11:0] response_tag = inject ? injected_tag : bus_response_tag;
wire [1:0] response_ready = inject ? 2'b11 : memory_ready & {2{!hold_responses}};

// Both pipelined forks receive the same responses through separate adapters.
// Owner 00 is reserved for the controller. Each fork uses three of four payload bits.
tb_arbiter_fork #(.OWNER_ID(1)) first_fork(
 .clock(clock), .reset(reset), .oe(oe & ~sibling_oe), .we(injected_we), .request_tag(request_tag),
 .bus_oe(bus_oe), .bus_we(bus_we), .bus_request_tag(bus_request_tag),
 .response_tag(response_tag), .response_ready(response_ready), .memory_data(memory_data),
 .memory_tag(memory_tag), .local_ready(local_ready), .local_bp(local_bp), .response_bp(response_bp),
 .ready(ready), .tag(tag), .data(data));
tb_arbiter_fork #(.OWNER_ID(2)) sibling_fork(
 .clock(clock), .reset(reset), .oe(oe & sibling_oe), .we(2'b00), .request_tag(request_tag),
 .bus_oe(sibling_bus_oe), .bus_we(), .bus_request_tag(sibling_request_tag),
 .response_tag(response_tag), .response_ready(response_ready), .memory_data(memory_data),
 .memory_tag(), .local_ready(), .local_bp(), .response_bp(sibling_response_bp),
 .ready(sibling_ready), .tag(sibling_tag), .data(sibling_data));

// Two masters share a one-bit owner field. Echo the OR-merged request tags
// to both adapters, with the fork asking to stall both response channels.
reg [1:0] fork_oe = 2'b01;
reg [1:0] pair_ready = 2'b11;
wire [7:0] fork_tag, controller_tag;
wire [7:0] pair_tag = fork_tag | controller_tag;
wire [5:0] returned_tag;
wire [1:0] fork_ready, controller_ready, fork_bp, controller_bp;
memory_bus_tag_adapter #(.OWNER_BITS(1), .OWNER_ID(1),
 .PORTSIZE_Mout_oe_ram(2), .PORTSIZE_Mout_we_ram(2), .PORTSIZE_Mout_tag(2),
 .PORTSIZE_M_tag(2), .PORTSIZE_M_DataRdy(2), .PORTSIZE_M_back_pressure(2),
 .PORTSIZE_local_Mout_oe_ram(2), .PORTSIZE_local_Mout_we_ram(2), .PORTSIZE_local_Mout_tag(2),
 .PORTSIZE_local_M_tag(2), .PORTSIZE_local_M_DataRdy(2), .PORTSIZE_local_M_back_pressure(2),
 .BITSIZE_local_Mout_tag(3), .BITSIZE_local_M_tag(3), .BITSIZE_Mout_tag(4), .BITSIZE_M_tag(4)) unpadded_fork(
 .local_Mout_oe_ram(fork_oe), .local_Mout_we_ram(2'b00), .local_Mout_tag({3'b110,3'b101}),
 .Mout_oe_ram(), .Mout_we_ram(), .Mout_tag(fork_tag),
 .M_tag(pair_tag), .M_DataRdy(pair_ready), .local_M_DataRdy(fork_ready), .local_M_tag(returned_tag),
 .local_M_back_pressure(2'b11), .M_back_pressure(fork_bp));
memory_bus_tag_adapter #(.OWNER_BITS(1), .OWNER_ID(0),
 .PORTSIZE_Mout_oe_ram(2), .PORTSIZE_Mout_we_ram(2), .PORTSIZE_Mout_tag(2),
 .PORTSIZE_M_tag(2), .PORTSIZE_M_DataRdy(2), .PORTSIZE_M_back_pressure(2),
 .PORTSIZE_local_Mout_oe_ram(2), .PORTSIZE_local_Mout_we_ram(2), .PORTSIZE_local_Mout_tag(2),
 .PORTSIZE_local_M_tag(2), .PORTSIZE_local_M_DataRdy(2), .PORTSIZE_local_M_back_pressure(2),
 .BITSIZE_local_Mout_tag(1), .BITSIZE_local_M_tag(1), .BITSIZE_Mout_tag(4), .BITSIZE_M_tag(4)) controller(
 .local_Mout_oe_ram(~fork_oe), .local_Mout_we_ram(2'b00), .local_Mout_tag(2'b00),
 .Mout_oe_ram(), .Mout_we_ram(), .Mout_tag(controller_tag),
 .M_tag(pair_tag), .M_DataRdy(pair_ready), .local_M_DataRdy(controller_ready), .local_M_tag(),
 .local_M_back_pressure(2'b00), .M_back_pressure(controller_bp));
initial
begin : check_two_masters
 #1;
 if(controller_tag !== 0 || pair_tag !== 8'b0000_1101 || returned_tag[2:0] !== 3'b101)
   $fatal(1,"Incorrect unpadded tag on channel 0");
 if(fork_ready !== 2'b01 || controller_ready !== 2'b10 || fork_bp !== 2'b01 || controller_bp !== 0)
   $fatal(1,"Controller response stalled on channel 1");
 fork_oe=2'b10;
 #1;
 if(controller_tag !== 0 || pair_tag !== 8'b1110_0000 || returned_tag[5:3] !== 3'b110)
   $fatal(1,"Incorrect unpadded tag on channel 1");
 if(fork_ready !== 2'b10 || controller_ready !== 2'b01 || fork_bp !== 2'b10 || controller_bp !== 0)
   $fatal(1,"Controller response stalled on channel 0");
 pair_ready=0;
 #1;
 if(fork_ready !== 0 || controller_ready !== 0 || fork_bp !== 0 || controller_bp !== 0)
   $fatal(1,"Stale owner triggered ready or backpressure");
end

reg pending [0:7];
reg [63:0] expected [0:7];
integer completed = 0, collisions = 0, parallel_responses = 0, sibling_responses = 0;
TestbenchMEMRamulatorIntegrated #(.index(0), .QUEUE_SIZE(DEPTH),
 .BITSIZE_Mout_oe_ram(2), .BITSIZE_Mout_we_ram(2), .BITSIZE_Mout_addr_ram(128),
 .BITSIZE_Mout_Wdata_ram(128), .BITSIZE_Mout_data_ram_size(14), .BITSIZE_Mout_tag(12),
 .BITSIZE_M_tag(12), .BITSIZE_M_DataRdy(2), .BITSIZE_M_Rdata_ram(128),
 .BITSIZE_M_back_pressure(2), .BITSIZE_Mout_back_pressure(2)) memory(
 .clock(clock), .reset(reset), .setup_port(setup_port), .done_port(done_port),
 .Mout_oe_ram(bus_oe | sibling_bus_oe), .Mout_we_ram(2'b0), .Mout_addr_ram(addr), .Mout_Wdata_ram(128'b0),
 .Mout_data_ram_size({7'd64,7'd64}), .Mout_tag(memory_request_tag), .Mout_back_pressure(request_bp),
 .M_DataRdy(memory_ready), .M_Rdata_ram(memory_data), .M_tag(bus_response_tag),
 .M_back_pressure(hold_responses ? 2'b11 : response_bp | sibling_response_bp | inactive_response_bp));
// Inactive fork-call arbiters share the bus response inputs and merge their
// backpressure outputs. Their stale selectors must not stall another fork.
Arbiter_connection_interface #(.ARBITER_TYPE(1), .INNER_TAG(0), .IS_PIPELINED(0),
 .SELECTOR_SIZE(2), .PORTSIZE_Mout_oe_ram(4), .PORTSIZE_Mout_we_ram(4),
 .PORTSIZE_Mout_addr_ram(4), .PORTSIZE_Mout_Wdata_ram(4), .PORTSIZE_Mout_data_ram_size(4),
 .PORTSIZE_M_DataRdy(2), .BITSIZE_M_Rdata_ram(64), .PORTSIZE_M_Rdata_ram(2),
 .BITSIZE_M_tag(3), .PORTSIZE_M_tag(2), .PORTSIZE_Mout_oe_ram_out(2),
 .PORTSIZE_Mout_we_ram_out(2), .PORTSIZE_Mout_addr_ram_out(2),
 .PORTSIZE_Mout_Wdata_ram_out(2), .PORTSIZE_Mout_data_ram_size_out(2),
 .PORTSIZE_M_DataRdy_out(4), .BITSIZE_M_Rdata_ram_out(64), .PORTSIZE_M_Rdata_ram_out(4),
 .PORTSIZE_M_back_pressure(2), .PORTSIZE_Mout_back_pressure(4),
 .PORTSIZE_Mout_back_pressure_out(2)) inactive_dut(
 .clock(clock), .reset(reset), .Mout_oe_ram(4'b0), .Mout_we_ram(4'b0),
 .Mout_addr_ram(4'b0), .Mout_Wdata_ram(4'b0), .Mout_data_ram_size(4'b0),
 .Mout_tag(1'b0), .Mout_back_pressure_out(2'b0),
 .M_DataRdy(memory_ready & {2{!hold_responses}}), .M_tag(memory_tag), .M_Rdata_ram(memory_data),
 .M_back_pressure(inactive_response_bp));
always @(posedge clock)
begin : check
 integer port_index, t, delivered;
 if(!reset && !hold_responses)
 begin
  if(inactive_response_bp !== 0) $fatal(1,"Inactive arbiter stalled another fork's response");
  if(sibling_response_bp !== 0) $fatal(1,"Sibling stalled another fork");
  if(!sibling_round && sibling_ready !== 0) $fatal(1,"Local response leaked into sibling");
  delivered = 0;
  if(sibling_round && memory_ready[1])
  begin
   if(bus_response_tag !== {6'b10_0111,6'b01_0110} || local_ready !== 2'b01 ||
      ready !== 4'b1000 || local_bp !== 0 || response_bp !== 0)
     $fatal(1,"Sibling response interfered with local completion");
   if(!pending[7] || sibling_ready !== 4'b1000 || sibling_tag[3] !== 1 || sibling_data[255:192] !== expected[7])
     $fatal(1,"Invalid sibling completion");
   pending[7] = 0;
   sibling_responses = sibling_responses + 1;
   completed = completed + 1;
  end
  if(response_bp != 0)
  begin
   if(response_bp !== (collisions%2==0 ? 2'b10 : 2'b01)) $fatal(1,"Round-robin fairness");
   collisions = collisions + 1;
  end
  for(port_index=0; port_index<4; port_index=port_index+1)
  begin
   if(ready[port_index])
   begin
    t = port_index*2 + tag[port_index];
    if(!pending[t]) $fatal(1,"Unexpected/duplicate response tag=%0d",t);
    if(data[port_index*64+:64] !== expected[t]) $fatal(1,"Corrupted response tag=%0d",t);
    pending[t] = 0;
    completed = completed + 1;
    delivered = delivered + 1;
   end
  end
  if(delivered==2) parallel_responses = parallel_responses + 1;
 end
end
initial
begin : run
 integer round_index, channel, t, index;
 if((m_next(1) & 255) != 2) $fatal(1,"MDPI setup");
 for(t=0;t<8;t=t+1) pending[t]=0;
 repeat(3) @(negedge clock);
 reset=0; setup_port=1;
 repeat(2) @(negedge clock);
 setup_port=0;
 // Two controller completions with identical tags must neither advance the
 // round-robin arbiter nor appear as a completion of requester zero.
 inject=1;
 injected_we=2'b10;
 #1;
 if(bus_request_tag !== {6'b01_0000,6'b00_0000} || bus_we !== 2'b10) $fatal(1,"Write/idle tag");
 if(ready !== 0 || local_bp !== 0 || response_bp !== 0 || sibling_ready !== 0 || sibling_response_bp !== 0)
   $fatal(1,"Controller response leaked into fork");
 @(negedge clock);
 injected_we=0;
 injected_tag={6'b10_0110,6'b01_0110};
 #1;
 if(local_ready !== 2'b01 || ready !== 4'b1000 || local_bp !== 0) $fatal(1,"Sibling response collision");
 if(sibling_ready !== 4'b1000 || sibling_tag[3] !== 0 || sibling_response_bp !== 0)
   $fatal(1,"Sibling lost its context on channel 1");
 injected_tag={6'b01_0111,6'b10_0111};
 #1;
 if(local_ready !== 2'b10 || ready !== 4'b1000 || tag[3] !== 1 || local_bp !== 0) $fatal(1,"Lost context");
 // The same local tag must complete independently at both forks on either channel.
 if(sibling_ready !== 4'b1000 || sibling_tag[3] !== 1 || sibling_response_bp !== 0)
   $fatal(1,"Sibling lost its context on channel 0");
 injected_tag={6'b10_0110,6'b10_0111};
 #1;
 if(ready !== 0 || response_bp !== 0 || sibling_ready !== 4'b1000 || sibling_response_bp !== 2'b10)
   $fatal(1,"Sibling collision was not isolated");
 inject=0;
 for(round_index=0;round_index<9;round_index=round_index+1)
 begin
  hold_responses=1;
  // The next real collision must still give priority to channel 1.
  sibling_round=(round_index==2);
  for(channel=0;channel<2;channel=channel+1)
  begin
   t = channel==0 ? 6 : (round_index%2==0 ? 7 : 3);
   request_tag_next[channel*3+:3] = t;
   index = round_index*32 + channel*16;
   addr_next[channel*64+:64] = 64'h40000000 + index*4;
   expected[t] = {((index+1) ^ 32'h13579bdf), (index ^ 32'h13579bdf)};
   pending[t]=1;
  end
  oe_next=2'b11;
  @(negedge clock);
  @(posedge clock);
  if(memory_request_tag !== {sibling_round ? 2'b10 : 2'b01,1'b0,request_tag[5:3],2'b01,1'b0,request_tag[2:0]})
    $fatal(1,"Incorrect owner prefix or padding");
  if(request_bp!=0) $fatal(1,"Unexpected request stall");
  oe_next=0;
  @(negedge clock);
  wait(memory_ready==2'b11);
  @(negedge clock); hold_responses=0;
  wait(completed==(round_index+1)*2);
  @(negedge clock);
  #1;
 end
 if(collisions!=4 || parallel_responses!=4 || sibling_responses!=1) $fatal(1,"Missing response coverage");
 done_port=1;
 $display("PASS real Ramulator response arbitration: collisions=%0d parallel=%0d sibling=%0d",
          collisions,parallel_responses,sibling_responses);
 $finish;
end
initial begin #100000; $fatal(1,"Response arbiter timeout"); end
endmodule

// Drive requests at the fork's bus boundary and exercise its complete response path.
module tb_arbiter_fork #(parameter OWNER_ID = 1)(
 input wire clock, reset,
 input wire [1:0] oe, we,
 input wire [5:0] request_tag,
 output wire [1:0] bus_oe, bus_we,
 output wire [11:0] bus_request_tag,
 input wire [11:0] response_tag,
 input wire [1:0] response_ready,
 input wire [127:0] memory_data,
 output wire [5:0] memory_tag,
 output wire [1:0] local_ready, local_bp, response_bp,
 output wire [3:0] ready, tag,
 output wire [255:0] data);
memory_bus_tag_adapter #(.OWNER_BITS(2), .OWNER_ID(OWNER_ID),
 .PORTSIZE_Mout_oe_ram(2), .PORTSIZE_Mout_we_ram(2), .PORTSIZE_Mout_tag(2),
 .PORTSIZE_M_tag(2), .PORTSIZE_M_DataRdy(2), .PORTSIZE_M_back_pressure(2),
 .PORTSIZE_local_Mout_oe_ram(2), .PORTSIZE_local_Mout_we_ram(2), .PORTSIZE_local_Mout_tag(2),
 .PORTSIZE_local_M_tag(2), .PORTSIZE_local_M_DataRdy(2), .PORTSIZE_local_M_back_pressure(2),
 .BITSIZE_local_Mout_tag(3), .BITSIZE_local_M_tag(3), .BITSIZE_Mout_tag(6), .BITSIZE_M_tag(6)) adapter(
 .local_Mout_oe_ram(oe), .local_Mout_we_ram(we), .local_Mout_tag(request_tag),
 .Mout_oe_ram(bus_oe), .Mout_we_ram(bus_we), .Mout_tag(bus_request_tag),
 .M_tag(response_tag),
 .M_DataRdy(response_ready),
 .local_M_DataRdy(local_ready), .local_M_tag(memory_tag),
 .local_M_back_pressure(local_bp), .M_back_pressure(response_bp));

Arbiter_connection_interface #(.ARBITER_TYPE(1),
    .INNER_TAG(1),
    .SELECTOR_SIZE(2),
    .IS_PIPELINED(1),
    .BITSIZE_Mout_oe_ram(1),
    .PORTSIZE_Mout_oe_ram(4),
    .BITSIZE_Mout_we_ram(1),
    .PORTSIZE_Mout_we_ram(4),
    .BITSIZE_Mout_addr_ram(64),
    .PORTSIZE_Mout_addr_ram(4),
    .BITSIZE_Mout_Wdata_ram(64),
    .PORTSIZE_Mout_Wdata_ram(4),
    .BITSIZE_Mout_data_ram_size(7),
    .PORTSIZE_Mout_data_ram_size(4),
    .BITSIZE_Mout_tag(1),
    .PORTSIZE_Mout_tag(4),
    .BITSIZE_M_DataRdy(1),
    .PORTSIZE_M_DataRdy(2),
    .BITSIZE_M_Rdata_ram(64),
    .PORTSIZE_M_Rdata_ram(2),
    .BITSIZE_M_tag(3),
    .PORTSIZE_M_tag(2),
    .BITSIZE_Mout_oe_ram_out(1),
    .PORTSIZE_Mout_oe_ram_out(2),
    .BITSIZE_Mout_we_ram_out(1),
    .PORTSIZE_Mout_we_ram_out(2),
    .BITSIZE_Mout_addr_ram_out(64),
    .PORTSIZE_Mout_addr_ram_out(2),
    .BITSIZE_Mout_Wdata_ram_out(64),
    .PORTSIZE_Mout_Wdata_ram_out(2),
    .BITSIZE_Mout_data_ram_size_out(7),
    .PORTSIZE_Mout_data_ram_size_out(2),
    .BITSIZE_Mout_tag_out(3),
    .PORTSIZE_Mout_tag_out(2),
    .BITSIZE_M_DataRdy_out(1),
    .PORTSIZE_M_DataRdy_out(4),
    .BITSIZE_M_Rdata_ram_out(64),
    .PORTSIZE_M_Rdata_ram_out(4),
    .BITSIZE_M_tag_out(1),
    .PORTSIZE_M_tag_out(4),
    .BITSIZE_M_back_pressure(1),
    .PORTSIZE_M_back_pressure(2),
    .BITSIZE_Mout_back_pressure(1),
    .PORTSIZE_Mout_back_pressure(4),
    .BITSIZE_Mout_back_pressure_out(1),
    .PORTSIZE_Mout_back_pressure_out(2)) dut(
 .clock(clock),.reset(reset),
 .Mout_oe_ram(4'b0),.Mout_we_ram(4'b0),.Mout_addr_ram(256'b0),.Mout_Wdata_ram(256'b0),
 .Mout_data_ram_size(28'b0),.Mout_tag(4'b0),.Mout_back_pressure_out(2'b0),
 .M_DataRdy(local_ready),.M_tag(memory_tag),.M_Rdata_ram(memory_data),
 .M_back_pressure(local_bp), .M_DataRdy_out(ready),.M_tag_out(tag),.M_Rdata_ram_out(data));
endmodule
