// ===== EX3: AXI4-Lite register slave - behavioral Verilog RTL =====
module axil_slave(
  input aclk, aresetn,                              // clock, active-low reset
  input awvalid, output reg awready, input [31:0] awaddr,        // write address channel
  input wvalid,  output reg wready,  input [31:0] wdata, input [3:0] wstrb, // write data channel
  output reg bvalid, input bready, output reg [1:0] bresp,       // write response channel
  input arvalid, output reg arready, input [31:0] araddr,        // read address channel
  output reg rvalid, input rready, output reg [31:0] rdata, output reg [1:0] rresp); // read data channel
  reg [31:0] regs [0:3];                            // 4 registers
  reg [31:0] t;                                     // temp for byte-lane merge
  integer i;                                        // reset loop
  always @(posedge aclk or negedge aresetn) begin
    if (!aresetn) begin                             // reset everything
      awready<=0; wready<=0; bvalid<=0; bresp<=0; arready<=0; rvalid<=0; rdata<=0; rresp<=0;
      for (i=0;i<4;i=i+1) regs[i] <= 0;
    end else begin
      awready <= 0; wready <= 0; arready <= 0;      // ready signals are 1-cycle pulses
      if (awvalid && wvalid && !bvalid && !awready) begin // both address and data present
        awready <= 1; wready <= 1; bvalid <= 1;     // accept both, raise response
        if (awaddr[31:4] == 0) begin                // address inside register window
          t = regs[awaddr[3:2]];                    // fetch current value
          if (wstrb[0]) t[7:0]   = wdata[7:0];      // lane 0
          if (wstrb[1]) t[15:8]  = wdata[15:8];     // lane 1
          if (wstrb[2]) t[23:16] = wdata[23:16];    // lane 2
          if (wstrb[3]) t[31:24] = wdata[31:24];    // lane 3
          regs[awaddr[3:2]] <= t;                   // commit merged word
          bresp <= 2'b00;                           // OKAY
        end else bresp <= 2'b10;                    // SLVERR
      end
      if (bvalid && bready) bvalid <= 0;            // response consumed
      if (arvalid && !rvalid && !arready) begin     // read request
        arready <= 1; rvalid <= 1;                  // accept and respond
        if (araddr[31:4] == 0) begin rdata <= regs[araddr[3:2]]; rresp <= 2'b00; end // OKAY
        else begin rdata <= 0; rresp <= 2'b10; end  // SLVERR
      end
      if (rvalid && rready) rvalid <= 0;            // read data consumed
    end
  end
endmodule

module tb;
  reg aclk=0, aresetn=0, awvalid=0, wvalid=0, bready=0, arvalid=0, rready=0; // drivers
  reg [31:0] awaddr=0, wdata=0, araddr=0; reg [3:0] wstrb=4'hF;             // drivers
  wire awready, wready, bvalid, arready, rvalid; wire [1:0] bresp, rresp; wire [31:0] rdata; // outputs
  axil_slave dut(aclk,aresetn,awvalid,awready,awaddr,wvalid,wready,wdata,wstrb,bvalid,bready,bresp,
                 arvalid,arready,araddr,rvalid,rready,rdata,rresp); // DUT
  always #5 aclk = ~aclk;                           // clock
  reg hs;                                           // handshake-seen flag
  task write(input [31:0] a, input [31:0] d, input [3:0] s); begin // write helper
    @(posedge aclk); #1 awvalid=1; wvalid=1; awaddr=a; wdata=d; wstrb=s; // present AW and W
    hs=0; while (!hs) begin @(negedge aclk); hs=awready; end // sample ready at falling edge (race-free)
    @(posedge aclk); #1 awvalid=0; wvalid=0;        // handshake happened at that rising edge
    hs=0; while (!hs) begin @(negedge aclk); hs=bvalid; end  // wait for write response
    @(posedge aclk); #1 bready=1;                   // master now ready for B
    @(posedge aclk); #1 bready=0;                   // B handshake done
  end endtask
  task read(input [31:0] a); begin                  // read helper
    @(posedge aclk); #1 arvalid=1; araddr=a;        // present AR
    hs=0; while (!hs) begin @(negedge aclk); hs=arready; end // wait for accept
    @(posedge aclk); #1 arvalid=0;                  // handshake done
    hs=0; while (!hs) begin @(negedge aclk); hs=rvalid; end  // wait for data
    $display("RD 0x%h = 0x%h resp=%0d", a, rdata, rresp); // report
    @(posedge aclk); #1 rready=1;                   // accept R
    @(posedge aclk); #1 rready=0;                   // R handshake done
  end endtask
  initial begin
    #22 aresetn=1;                                  // release reset
    write(0, 32'h11223344, 4'hF);                   // full write
    write(0, 32'hAABBCCDD, 4'b0011);                // partial write
    read(0);                                        // expect 1122CCDD
    read(32'h40);                                   // expect resp=2 (SLVERR)
    #30 $finish;
  end
endmodule
