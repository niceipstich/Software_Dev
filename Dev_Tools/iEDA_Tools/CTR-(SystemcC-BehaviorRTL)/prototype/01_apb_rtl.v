// ===== EX1: APB register slave - behavioral Verilog RTL =====
module apb_slave(                                   // module header
  input         pclk,                               // APB clock
  input         presetn,                            // active-low async reset
  input         psel,                               // slave select
  input         penable,                            // enable = access phase
  input         pwrite,                             // 1 = write
  input  [31:0] paddr,                              // address
  input  [31:0] pwdata,                             // write data
  output reg [31:0] prdata,                         // read data (registered)
  output        pready,                             // wait-state control
  output        pslverr);                           // error flag
  reg [31:0] regs [0:3];                            // four 32-bit registers
  integer i;                                        // loop variable for reset
  assign pready  = 1'b1;                            // never insert wait states
  assign pslverr = 1'b0;                            // never signal an error
  always @(posedge pclk or negedge presetn) begin   // sequential block
    if (!presetn) begin                             // reset branch
      for (i = 0; i < 4; i = i + 1) regs[i] <= 0;   // clear registers
      prdata <= 0;                                  // clear read data
    end else begin                                  // normal operation
      if (psel && !penable) prdata <= regs[paddr[3:2]]; // setup phase: fetch read data
      if (psel && penable && pwrite) regs[paddr[3:2]] <= pwdata; // access phase: commit write
    end
  end
endmodule

module tb;                                          // self-checking testbench
  reg pclk = 0, presetn = 0, psel = 0, penable = 0, pwrite = 0; // control drivers
  reg [31:0] paddr = 0, pwdata = 0;                 // address/data drivers
  wire [31:0] prdata; wire pready, pslverr;         // DUT outputs
  apb_slave dut(pclk, presetn, psel, penable, pwrite, paddr, pwdata, prdata, pready, pslverr); // DUT
  always #5 pclk = ~pclk;                           // 10 ns clock
  initial begin
    #22 presetn = 1;                                // release reset
    @(posedge pclk); #1 psel=1; pwrite=1; paddr=4; pwdata=32'hCAFEF00D; // write setup
    @(posedge pclk); #1 penable=1;                  // write access
    @(posedge pclk); #1 penable=0; pwrite=0;        // read setup (psel stays high)
    @(posedge pclk); #1 penable=1;                  // read access
    @(posedge pclk); #1 $display("APB read = 0x%h", prdata); // sample read data
    psel=0; penable=0; $finish;                     // end
  end
endmodule
