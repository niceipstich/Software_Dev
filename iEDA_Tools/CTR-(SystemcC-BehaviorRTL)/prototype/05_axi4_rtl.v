// ===== EX5: AXI4 burst memory - behavioral Verilog RTL (32-bit INCR bursts, full-word strobes assumed) =====
module axi4_mem(
  input aclk, aresetn,                              // clock, active-low reset
  input [3:0] awid, input [31:0] awaddr, input [7:0] awlen, input awvalid, output awready, // AW channel
  input [31:0] wdata, input wlast, input wvalid, output wready,                              // W channel
  output [3:0] bid, output [1:0] bresp, output bvalid, input bready,                         // B channel
  input [3:0] arid, input [31:0] araddr, input [7:0] arlen, input arvalid, output arready,   // AR channel
  output [3:0] rid, output [31:0] rdata, output [1:0] rresp, output rlast, output rvalid, input rready); // R channel
  reg [31:0] mem [0:255];                           // 1 KB memory
  reg [1:0]  wst, rst;                              // write / read FSM states (0 addr, 1 data, 2 resp)
  reg [31:0] wa, ra; reg [7:0] rcnt; reg [3:0] wid_q, rid_q; // running addresses, beat counter, latched IDs
  assign awready = (wst == 0);                      // accept address when idle
  assign wready  = (wst == 1);                      // accept data after address
  assign bvalid  = (wst == 2);                      // response after WLAST
  assign bid = wid_q; assign bresp = 2'b00;         // echo ID, OKAY
  assign arready = (rst == 0);                      // accept read address when idle
  assign rvalid  = (rst == 1);                      // stream data after address
  assign rdata   = mem[ra[9:2]];                    // word at current address
  assign rlast   = (rcnt == 0);                     // last beat when counter hits 0
  assign rid = rid_q; assign rresp = 2'b00;         // echo ID, OKAY
  always @(posedge aclk or negedge aresetn) begin   // write FSM
    if (!aresetn) begin wst <= 0; wa <= 0; wid_q <= 0; end
    else case (wst)
      0: if (awvalid) begin wa <= awaddr; wid_q <= awid; wst <= 1; end // latch AW
      1: if (wvalid) begin mem[wa[9:2]] <= wdata; wa <= wa + 4; if (wlast) wst <= 2; end // store beat, INCR
      2: if (bready) wst <= 0;                      // response accepted
    endcase
  end
  always @(posedge aclk or negedge aresetn) begin   // read FSM
    if (!aresetn) begin rst <= 0; ra <= 0; rcnt <= 0; rid_q <= 0; end
    else case (rst)
      0: if (arvalid) begin ra <= araddr; rcnt <= arlen; rid_q <= arid; rst <= 1; end // latch AR
      1: if (rready) begin ra <= ra + 4; if (rcnt == 0) rst <= 0; else rcnt <= rcnt - 1; end // next beat
    endcase
  end
endmodule

module tb;
  reg aclk=0, aresetn=0, awvalid=0, wvalid=0, wlast=0, bready=0, arvalid=0, rready=0; // drivers
  reg [3:0] awid=0, arid=0; reg [31:0] awaddr=0, wdata=0, araddr=0; reg [7:0] awlen=0, arlen=0; reg hs; integer i; // more
  wire awready, wready, bvalid, arready, rlast, rvalid; wire [3:0] bid, rid; wire [1:0] bresp, rresp; wire [31:0] rdata; // outputs
  axi4_mem dut(aclk,aresetn,awid,awaddr,awlen,awvalid,awready,wdata,wlast,wvalid,wready,bid,bresp,bvalid,bready,
               arid,araddr,arlen,arvalid,arready,rid,rdata,rresp,rlast,rvalid,rready); // DUT
  always #5 aclk = ~aclk;                           // clock
  initial begin
    #22 aresetn = 1;                                // release reset
    @(posedge aclk); #1 awvalid=1; awaddr=32'h40; awlen=3; awid=5; // AW: 4-beat burst
    hs=0; while(!hs) begin @(negedge aclk); hs=awready; end        // wait for ready (race-free)
    @(posedge aclk); #1 awvalid=0;                  // AW handshake done
    for (i=0;i<4;i=i+1) begin                       // 4 W beats
      wvalid=1; wdata=32'hA0+i; wlast=(i==3);       // present beat
      hs=0; while(!hs) begin @(negedge aclk); hs=wready; end       // wait for ready
      @(posedge aclk); #1;                          // handshake edge
    end
    wvalid=0; wlast=0;                              // W done
    hs=0; while(!hs) begin @(negedge aclk); hs=bvalid; end         // wait for B
    @(posedge aclk); #1 bready=1; @(posedge aclk); #1 bready=0;    // accept B
    @(posedge aclk); #1 arvalid=1; araddr=32'h40; arlen=3; arid=6; // AR: 4-beat burst
    hs=0; while(!hs) begin @(negedge aclk); hs=arready; end        // wait for ready
    @(posedge aclk); #1 arvalid=0; rready=1;        // AR done, ready for data
    for (i=0;i<4;i=i+1) begin                       // 4 R beats
      @(negedge aclk); $display("R beat %0d: 0x%h last=%b id=%0d", i, rdata, rlast, rid); // log
      @(posedge aclk); #1;                          // handshake edge
    end
    rready=0; $finish;                              // end
  end
endmodule
