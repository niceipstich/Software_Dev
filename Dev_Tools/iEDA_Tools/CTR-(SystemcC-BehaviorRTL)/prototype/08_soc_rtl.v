// ===== EX8: mini-SoC - 3 AXI4 master BFMs -> round-robin interconnect -> 1 memory (behavioral Verilog, SYNCHRONOUS reset) =====
// Simplified AXI4: INCR 32-bit bursts, no IDs (the interconnect remembers which master owns the write/read path).
module axi4_mem(                                    // responder
  input clk, rstn,
  input [31:0] awaddr, input [7:0] awlen, input awvalid, output awready, // AW
  input [31:0] wdata, input wlast, input wvalid, output wready,          // W
  output bvalid, input bready,                                           // B
  input [31:0] araddr, input [7:0] arlen, input arvalid, output arready, // AR
  output [31:0] rdata, output rlast, output rvalid, input rready);       // R
  reg [31:0] mem [0:255]; integer i;                // 1 KB memory
  initial for (i=0;i<256;i=i+1) mem[i]=0;           // simulation-only init
  reg [1:0] wst, rst; reg [31:0] wa, ra; reg [7:0] rcnt; // FSM state, running addresses, beat counter
  assign awready=(wst==0); assign wready=(wst==1); assign bvalid=(wst==2); // write handshakes
  assign arready=(rst==0); assign rvalid=(rst==1);  // read handshakes
  assign rdata=mem[ra[9:2]]; assign rlast=(rcnt==0); // read data / last
  always @(posedge clk) begin                       // write FSM, synchronous reset
    if (!rstn) begin wst<=0; wa<=0; end
    else case (wst)
      0: if (awvalid) begin wa<=awaddr; wst<=1; end // latch AW
      1: if (wvalid) begin mem[wa[9:2]]<=wdata; wa<=wa+4; if (wlast) wst<=2; end // store beat
      2: if (bready) wst<=0;                        // B accepted
    endcase
  end
  always @(posedge clk) begin                       // read FSM, synchronous reset
    if (!rstn) begin rst<=0; ra<=0; rcnt<=0; end
    else case (rst)
      0: if (arvalid) begin ra<=araddr; rcnt<=arlen; rst<=1; end // latch AR
      1: if (rready) begin ra<=ra+4; if (rcnt==0) rst<=0; else rcnt<=rcnt-1; end // next beat
    endcase
  end
endmodule

module axi_xbar3(                                   // 3 masters -> 1 slave, round-robin per path
  input clk, rstn,
  input [2:0] m_awvalid, output [2:0] m_awready, input [95:0] m_awaddr, input [23:0] m_awlen, // master AW (packed x3)
  input [2:0] m_wvalid, output [2:0] m_wready, input [95:0] m_wdata, input [2:0] m_wlast,     // master W
  output [2:0] m_bvalid, input [2:0] m_bready,                                                // master B
  input [2:0] m_arvalid, output [2:0] m_arready, input [95:0] m_araddr, input [23:0] m_arlen, // master AR
  output [2:0] m_rvalid, input [2:0] m_rready, output [31:0] m_rdata, output m_rlast,         // master R (data bus shared)
  output s_awvalid, input s_awready, output [31:0] s_awaddr, output [7:0] s_awlen,            // slave AW
  output s_wvalid, input s_wready, output [31:0] s_wdata, output s_wlast,                     // slave W
  input s_bvalid, output s_bready,                                                            // slave B
  output s_arvalid, input s_arready, output [31:0] s_araddr, output [7:0] s_arlen,            // slave AR
  input s_rvalid, output s_rready, input [31:0] s_rdata, input s_rlast);                      // slave R
  reg [1:0] wst, rst, wm, rm, wlast_g, rlast_g;     // path FSMs, owner master, last granted (round robin)
  reg [1:0] wsel, rsel; reg wany, rany;             // combinational arbitration result
  always @* begin                                   // write arbiter: priority starts after last granted
    wany=0; wsel=0;
    case (wlast_g)
      2'd0: if (m_awvalid[1]) begin wsel=1; wany=1; end else if (m_awvalid[2]) begin wsel=2; wany=1; end else if (m_awvalid[0]) begin wsel=0; wany=1; end
      2'd1: if (m_awvalid[2]) begin wsel=2; wany=1; end else if (m_awvalid[0]) begin wsel=0; wany=1; end else if (m_awvalid[1]) begin wsel=1; wany=1; end
      default: if (m_awvalid[0]) begin wsel=0; wany=1; end else if (m_awvalid[1]) begin wsel=1; wany=1; end else if (m_awvalid[2]) begin wsel=2; wany=1; end
    endcase
  end
  always @* begin                                   // read arbiter (same scheme)
    rany=0; rsel=0;
    case (rlast_g)
      2'd0: if (m_arvalid[1]) begin rsel=1; rany=1; end else if (m_arvalid[2]) begin rsel=2; rany=1; end else if (m_arvalid[0]) begin rsel=0; rany=1; end
      2'd1: if (m_arvalid[2]) begin rsel=2; rany=1; end else if (m_arvalid[0]) begin rsel=0; rany=1; end else if (m_arvalid[1]) begin rsel=1; rany=1; end
      default: if (m_arvalid[0]) begin rsel=0; rany=1; end else if (m_arvalid[1]) begin rsel=1; rany=1; end else if (m_arvalid[2]) begin rsel=2; rany=1; end
    endcase
  end
  assign s_awvalid = (wst==0) & wany;               // forward the chosen AW
  assign s_awaddr  = m_awaddr[wsel*32 +: 32];       // mux address
  assign s_awlen   = m_awlen[wsel*8 +: 8];          // mux length
  assign m_awready = (s_awvalid & s_awready) ? (3'b001 << wsel) : 3'b000; // ready only to the winner
  assign s_wvalid  = (wst==1) & m_wvalid[wm];       // forward W of the owner
  assign s_wdata   = m_wdata[wm*32 +: 32];          // mux data
  assign s_wlast   = m_wlast[wm];                   // mux last
  assign m_wready  = ((wst==1) & s_wready) ? (3'b001 << wm) : 3'b000; // ready to owner only
  assign m_bvalid  = ((wst==2) & s_bvalid) ? (3'b001 << wm) : 3'b000; // B routed back to owner
  assign s_bready  = (wst==2) & m_bready[wm];       // owner's bready
  assign s_arvalid = (rst==0) & rany;               // forward the chosen AR
  assign s_araddr  = m_araddr[rsel*32 +: 32];       // mux address
  assign s_arlen   = m_arlen[rsel*8 +: 8];          // mux length
  assign m_arready = (s_arvalid & s_arready) ? (3'b001 << rsel) : 3'b000; // ready only to the winner
  assign m_rvalid  = ((rst==1) & s_rvalid) ? (3'b001 << rm) : 3'b000;    // R routed to owner
  assign s_rready  = (rst==1) & m_rready[rm];       // owner's rready
  assign m_rdata = s_rdata; assign m_rlast = s_rlast; // shared read bus
  always @(posedge clk) begin                       // write path FSM, synchronous reset
    if (!rstn) begin wst<=0; wm<=0; wlast_g<=2; end
    else case (wst)
      0: if (s_awvalid && s_awready) begin wm<=wsel; wlast_g<=wsel; wst<=1; end // grant
      1: if (s_wvalid && s_wready && s_wlast) wst<=2;                          // last beat
      2: if (s_bvalid && s_bready) wst<=0;                                     // B delivered
    endcase
  end
  always @(posedge clk) begin                       // read path FSM, synchronous reset
    if (!rstn) begin rst<=0; rm<=0; rlast_g<=2; end
    else case (rst)
      0: if (s_arvalid && s_arready) begin rm<=rsel; rlast_g<=rsel; rst<=1; end // grant
      1: if (s_rvalid && s_rready && s_rlast) rst<=0;                          // last beat
    endcase
  end
endmodule

module master_bfm #(parameter BASE=0, BEATS=4, SEED=0, ID=0)( // behavioral master: write burst, read it back, compare
  input clk, rstn,
  output reg awvalid, input awready, output reg [31:0] awaddr, output reg [7:0] awlen,
  output reg wvalid, input wready, output reg [31:0] wdata, output reg wlast,
  input bvalid, output reg bready,
  output reg arvalid, input arready, output reg [31:0] araddr, output reg [7:0] arlen,
  input rvalid, output reg rready, input [31:0] rdata, input rlast, output reg done);
  integer i, err; reg hs;                           // loop var, error count, handshake flag
  initial begin
    awvalid=0; wvalid=0; wlast=0; bready=0; arvalid=0; rready=0; done=0; err=0; awaddr=0; awlen=0; wdata=0; araddr=0; arlen=0; // idle
    wait (rstn==1); repeat (2) @(posedge clk);      // wait for reset release
    @(posedge clk); #1 awvalid=1; awaddr=BASE; awlen=BEATS-1; // issue AW
    hs=0; while (!hs) begin @(negedge clk); hs=awready; end   // wait until granted (race-free)
    @(posedge clk); #1 awvalid=0;                   // AW handshake done
    for (i=0;i<BEATS;i=i+1) begin                   // W beats
      wvalid=1; wdata=SEED+i; wlast=(i==BEATS-1);   // present beat
      hs=0; while (!hs) begin @(negedge clk); hs=wready; end  // wait for ready
      @(posedge clk); #1;                           // handshake edge
    end
    wvalid=0; wlast=0;                              // W done
    hs=0; while (!hs) begin @(negedge clk); hs=bvalid; end    // wait for B
    @(posedge clk); #1 bready=1; @(posedge clk); #1 bready=0; // accept B
    @(posedge clk); #1 arvalid=1; araddr=BASE; arlen=BEATS-1; // issue AR
    hs=0; while (!hs) begin @(negedge clk); hs=arready; end   // wait for grant
    @(posedge clk); #1 arvalid=0; rready=1;         // AR done, ready for data
    for (i=0;i<BEATS;i=i+1) begin                   // R beats
      @(negedge clk); while (!rvalid) @(negedge clk); // wait for valid
      if (rdata !== SEED+i) err=err+1;              // compare
      @(posedge clk); #1;                           // handshake edge
    end
    rready=0; done=1;                               // finished
    $display("%0t  master %0d (%0d beats @0x%0h): %s", $time, ID, BEATS, BASE, err ? "FAIL" : "PASS"); // report
  end
endmodule

module tb;
  reg clk=0, rstn=0; always #5 clk=~clk;            // clock + reset
  wire [2:0] awv, awr, wv, wr, wl, bv, br, arv, arr, rv, rr, done; // per-master handshake bits
  wire [95:0] awa, wd, ara; wire [23:0] awl, arl;   // packed address/data/len buses
  wire [31:0] rdata; wire rlast;                    // shared read bus
  wire s_awv, s_awr, s_wv, s_wr, s_wl, s_bv, s_br, s_arv, s_arr, s_rv, s_rr, s_rl; wire [31:0] s_awa, s_wd, s_ara, s_rd; wire [7:0] s_awl, s_arl; // slave side
  genvar g;
  generate for (g=0; g<3; g=g+1) begin : m          // instantiate CPU(4 beats), DMA(8), GPU(2)
    master_bfm #(.BASE(g*256), .BEATS(g==0 ? 4 : (g==1 ? 8 : 2)), .SEED((g+1)*32'h1000), .ID(g)) bfm(
      clk, rstn, awv[g], awr[g], awa[g*32+:32], awl[g*8+:8], wv[g], wr[g], wd[g*32+:32], wl[g],
      bv[g], br[g], arv[g], arr[g], ara[g*32+:32], arl[g*8+:8], rv[g], rr[g], rdata, rlast, done[g]);
  end endgenerate
  axi_xbar3 xbar(clk,rstn, awv,awr,awa,awl, wv,wr,wd,wl, bv,br, arv,arr,ara,arl, rv,rr,rdata,rlast,
    s_awv,s_awr,s_awa,s_awl, s_wv,s_wr,s_wd,s_wl, s_bv,s_br, s_arv,s_arr,s_ara,s_arl, s_rv,s_rr,s_rd,s_rl); // interconnect
  axi4_mem mem(clk,rstn, s_awa,s_awl,s_awv,s_awr, s_wd,s_wl,s_wv,s_wr, s_bv,s_br, s_ara,s_arl,s_arv,s_arr, s_rd,s_rl,s_rv,s_rr); // memory
  initial begin #22 rstn=1; end                     // release reset
  always @(posedge clk) if (&done) begin #20 $finish; end // end when all three masters finished
endmodule
