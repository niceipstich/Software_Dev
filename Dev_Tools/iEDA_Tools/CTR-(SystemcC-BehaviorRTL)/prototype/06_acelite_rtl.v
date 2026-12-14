// ===== EX6: ACE-Lite coherent slave - behavioral Verilog RTL (single-beat, snoop filter with 4 lines) =====
module acelite_slave(
  input aclk, aresetn,                              // clock, active-low reset
  input awvalid, output awready, input [31:0] awaddr, input [1:0] awdomain, input [2:0] awsnoop, // AW + ACE-Lite sideband
  input wvalid, output wready, input [31:0] wdata,                                               // W
  output reg bvalid, input bready,                                                               // B
  input arvalid, output arready, input [31:0] araddr, input [1:0] ardomain, input [3:0] arsnoop, // AR + sideband
  output reg rvalid, input rready, output reg [31:0] rdata, output reg rsnoop_hit,               // R (+ hit flag)
  input fill_valid, input [31:0] fill_addr,         // CPU cache fill notification (snoop filter set)
  output reg snoop_inval, output reg [31:0] snoop_addr); // snoop-invalidate request to the CPU cache
  reg [31:0] mem [0:63];                            // 256-byte memory
  reg [3:0]  line_v;                                // snoop filter: 4 x 16-byte lines
  integer i;                                        // loop variable for memory clear
  assign awready = awvalid & wvalid & ~bvalid;      // accept AW and W together (ready may depend on valid)
  assign wready  = awready;                         // same handshake
  assign arready = arvalid & ~rvalid;               // accept AR when R is free
  always @(posedge aclk or negedge aresetn) begin
    if (!aresetn) begin bvalid<=0; rvalid<=0; rdata<=0; rsnoop_hit<=0; line_v<=0; snoop_inval<=0; snoop_addr<=0;
      for (i=0;i<64;i=i+1) mem[i] <= 0;             // clear memory on reset
    end
    else begin
      snoop_inval <= 0;                             // pulse by default
      if (fill_valid) line_v[fill_addr[5:4]] <= 1;  // CPU allocated a line
      if (awready) begin                            // write accepted
        mem[awaddr[7:2]] <= wdata; bvalid <= 1;     // store, raise B
        if (awdomain != 2'b00 && awsnoop[2:1] == 2'b00 && line_v[awaddr[5:4]]) begin // shareable WriteUnique/WriteLineUnique hit
          snoop_inval <= 1; snoop_addr <= awaddr;   // ask CPU cache to invalidate
          line_v[awaddr[5:4]] <= 0;                 // update snoop filter (overrides fill above)
        end
      end
      if (bvalid && bready) bvalid <= 0;            // B consumed
      if (arready) begin                            // read accepted
        rdata <= mem[araddr[7:2]];                  // fetch data
        rsnoop_hit <= (ardomain != 2'b00) && (arsnoop == 4'b0000) && line_v[araddr[5:4]]; // ReadOnce hit?
        rvalid <= 1;                                // raise R
      end
      if (rvalid && rready) rvalid <= 0;            // R consumed
    end
  end
endmodule

module tb;
  reg aclk=0, aresetn=0, awvalid=0, wvalid=0, bready=0, arvalid=0, rready=0, fill_valid=0, hs; // drivers
  reg [31:0] awaddr=0, wdata=0, araddr=0, fill_addr=0; reg [1:0] awdomain=0, ardomain=0; reg [2:0] awsnoop=0; reg [3:0] arsnoop=0; // more
  wire awready, wready, bvalid, arready, rvalid, rsnoop_hit, snoop_inval; wire [31:0] rdata, snoop_addr; // outputs
  acelite_slave dut(aclk,aresetn,awvalid,awready,awaddr,awdomain,awsnoop,wvalid,wready,wdata,bvalid,bready,
    arvalid,arready,araddr,ardomain,arsnoop,rvalid,rready,rdata,rsnoop_hit,fill_valid,fill_addr,snoop_inval,snoop_addr); // DUT
  always #5 aclk = ~aclk;                           // clock
  always @(posedge aclk) if (snoop_inval) $display("%0t  slave: SNOOP INVALIDATE addr 0x%h", $time, snoop_addr); // monitor
  task fill(input [31:0] a); begin @(posedge aclk); #1 fill_valid=1; fill_addr=a; @(posedge aclk); #1 fill_valid=0; end endtask // CPU fill
  task wr(input [31:0] a, input [31:0] d, input [1:0] dom); begin // write
    @(posedge aclk); #1 awvalid=1; wvalid=1; awaddr=a; wdata=d; awdomain=dom; awsnoop=0; // present AW+W
    hs=0; while(!hs) begin @(negedge aclk); hs=awready; end       // ready seen before edge
    @(posedge aclk); #1 awvalid=0; wvalid=0;        // handshake edge passed
    hs=0; while(!hs) begin @(negedge aclk); hs=bvalid; end        // wait for B
    @(posedge aclk); #1 bready=1; @(posedge aclk); #1 bready=0;   // accept B
  end endtask
  task rd(input [31:0] a, input [1:0] dom); begin   // read
    @(posedge aclk); #1 arvalid=1; araddr=a; ardomain=dom; arsnoop=0; // present AR
    hs=0; while(!hs) begin @(negedge aclk); hs=arready; end       // wait ready
    @(posedge aclk); #1 arvalid=0;                  // handshake edge passed
    hs=0; while(!hs) begin @(negedge aclk); hs=rvalid; end        // wait R
    $display("%0t  master: ReadOnce 0x%h data=0x%h snoop_hit=%b", $time, a, rdata, rsnoop_hit); // log
    @(posedge aclk); #1 rready=1; @(posedge aclk); #1 rready=0;   // accept R
  end endtask
  initial begin
    #22 aresetn=1;                                  // release reset
    fill(32'h10);                                   // CPU caches line 1
    wr(32'h10, 32'h11, 2'd0);                       // WriteNoSnoop: no snoop
    wr(32'h10, 32'h22, 2'd1);                       // WriteUnique: snoop invalidate
    rd(32'h10, 2'd1);                               // ReadOnce: no hit
    fill(32'h20);                                   // CPU caches line 2
    rd(32'h20, 2'd1);                               // ReadOnce: hit
    #20 $finish;
  end
endmodule
