// ===== EX2: AHB-Lite memory slave - behavioral Verilog RTL =====
module ahb_mem(
  input         hclk, hresetn,                      // clock, active-low reset
  input         hsel,                               // slave select
  input  [31:0] haddr,                              // address
  input  [1:0]  htrans,                             // 2=NONSEQ, 3=SEQ, 0=IDLE
  input         hwrite,                             // direction
  input  [2:0]  hsize,                              // size (word assumed)
  input  [31:0] hwdata,                             // write data (data phase)
  input         hready_in,                          // bus ready
  output [31:0] hrdata,                             // read data (data phase)
  output        hready_out,                         // slave ready
  output        hresp);                             // 0 = OKAY
  reg [31:0] mem [0:63];                            // 256-byte memory
  reg [31:0] a_q;                                   // latched address phase
  reg        w_q, v_q;                              // latched write flag, valid flag
  assign hready_out = 1'b1;                         // zero wait states
  assign hresp      = 1'b0;                         // always OKAY
  assign hrdata     = mem[a_q[7:2]];                // read data for the latched address
  always @(posedge hclk or negedge hresetn) begin
    if (!hresetn) begin a_q <= 0; w_q <= 0; v_q <= 0; end // reset pipeline regs
    else if (hready_in) begin                       // advance pipeline when bus ready
      if (v_q && w_q) mem[a_q[7:2]] <= hwdata;      // data phase of previous write
      v_q <= hsel && htrans[1];                     // address phase valid if NONSEQ/SEQ
      w_q <= hwrite;                                // remember direction
      a_q <= haddr;                                 // remember address
    end
  end
endmodule

module tb;
  reg hclk=0, hresetn=0, hsel=0, hwrite=0, hready_in=1; // drivers
  reg [31:0] haddr=0, hwdata=0; reg [1:0] htrans=0; reg [2:0] hsize=3'd2; // more drivers
  wire [31:0] hrdata; wire hready_out, hresp;        // outputs
  ahb_mem dut(hclk,hresetn,hsel,haddr,htrans,hwrite,hsize,hwdata,hready_in,hrdata,hready_out,hresp); // DUT
  always #5 hclk = ~hclk;                           // 10 ns clock
  initial begin
    #22 hresetn = 1;                                // release reset
    @(posedge hclk); #1 hsel=1; htrans=2; hwrite=1; haddr=32'h10; // A-phase of write
    @(posedge hclk); #1 hwdata=32'hBEEF0001; hwrite=0;            // D-phase write + A-phase read
    @(posedge hclk); #1 htrans=0; hsel=0;                         // idle; read D-phase active
    @(posedge hclk); #1 $display("AHB read = 0x%h", hrdata);      // sample read data
    $finish;
  end
endmodule
